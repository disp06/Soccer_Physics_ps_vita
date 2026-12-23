#include "internal.h"
#include <atomic>
#include <curl/curl.h>
#include <mbedtls/sha256.h>
#include <psp2/kernel/threadmgr.h>
#include <psp2/net/net.h>
#include <psp2/net/netctl.h>
#include <psp2/sysmodule.h>
#include "cJSON.h"

bool installVerified();
namespace {
enum State { idle, checking, offline, current, offer, downloading, interrupted, invalid, verified, failed, installing, unavailable };
std::atomic<State> state{idle};
std::atomic<int> progress{0};
constexpr auto api="https://api.github.com/repos/disp06/Soccer_Physics_ps_vita/releases/latest";
constexpr auto partial=SAVE "update.part";
constexpr auto package=SAVE "update.vpk";
std::string url,digest,version;
long expected;
bool network(){
    static char pool[512*1024];
    static bool net=false,ctl=false;
    if(!net){
        if(sceSysmoduleIsLoaded(SCE_SYSMODULE_NET)!=0 && sceSysmoduleLoadModule(SCE_SYSMODULE_NET)<0)return false;
        SceNetInitParam params{pool,sizeof pool,0};
        net=sceNetInit(&params)>=0;
    }
    if(!net)return false;
    if(!ctl)ctl=sceNetCtlInit()>=0;
    int status=0;
    return sceNetCtlInetGetState(&status)>=0 && status==SCE_NETCTL_STATE_CONNECTED;
}
size_t receive(char *p,size_t a,size_t b,void *arg){
    auto &data=*static_cast<std::string*>(arg);
    if(data.size()+a*b>512*1024)return 0;
    data.append(p,a*b);return a*b;
}
size_t saveChunk(char *p,size_t a,size_t b,void *arg){
    FILE *f=static_cast<FILE*>(arg);
    long pos=ftell(f);
    if(pos<0 || a*b>size_t(expected-pos))return 0;
    progress=100*int64_t(pos)/expected;
    return fwrite(p,1,a*b,f);
}
CURL *request(const char *path){
    CURL *c=curl_easy_init();
    if(!c)return nullptr;
    curl_easy_setopt(c,CURLOPT_URL,path);
    curl_easy_setopt(c,CURLOPT_USERAGENT,"SoccerPhysics-Vita/1.04");
    curl_easy_setopt(c,CURLOPT_CAINFO,"app0:cacert.pem");
    curl_easy_setopt(c,CURLOPT_PROTOCOLS_STR,"https");
    curl_easy_setopt(c,CURLOPT_REDIR_PROTOCOLS_STR,"https");
    curl_easy_setopt(c,CURLOPT_FOLLOWLOCATION,1L);
    curl_easy_setopt(c,CURLOPT_MAXREDIRS,5L);
    curl_easy_setopt(c,CURLOPT_FAILONERROR,1L);
    curl_easy_setopt(c,CURLOPT_CONNECTTIMEOUT,8L);
    curl_easy_setopt(c,CURLOPT_TIMEOUT,180L);
    curl_easy_setopt(c,CURLOPT_LOW_SPEED_LIMIT,100L);
    curl_easy_setopt(c,CURLOPT_LOW_SPEED_TIME,15L);
    return c;
}
State parse(cJSON *root){
    auto str=[](cJSON *o,const char *k)->std::string{
        auto *v=cJSON_GetStringValue(cJSON_GetObjectItemCaseSensitive(o,k));
        return v?v:"";
    };
    version=str(root,"tag_name");
    if(!version.empty() && version[0]=='v')version.erase(0,1);
    int major,minor;char extra;
    if(sscanf(version.c_str(),"%3d.%2d%c",&major,&minor,&extra)!=2)return unavailable;
    if(major<1 || (major==1 && minor<=4))return current;
    cJSON *asset;
    cJSON_ArrayForEach(asset,cJSON_GetObjectItemCaseSensitive(root,"assets")){
        std::string name=str(asset,"name");
        if(name.size()<5 || name.substr(name.size()-4)!=".vpk")continue;
        digest=str(asset,"digest");url=str(asset,"browser_download_url");
        auto *size=cJSON_GetObjectItemCaseSensitive(asset,"size");
        if(!cJSON_IsNumber(size) || size->valueint<=0 || size->valueint>64*1024*1024 ||
           url.find("https://github.com/disp06/Soccer_Physics_ps_vita/releases/download/")!=0 ||
           digest.size()!=71 || digest.substr(0,7)!="sha256:" ||
           digest.find_first_not_of("0123456789abcdef",7)!=std::string::npos)continue;
        expected=size->valueint;return offer;
    }
    return unavailable;
}
State check(){
    std::string data;
    CURL *c=request(api);if(!c)return offline;
    curl_easy_setopt(c,CURLOPT_WRITEFUNCTION,receive);
    curl_easy_setopt(c,CURLOPT_WRITEDATA,&data);
    curl_easy_setopt(c,CURLOPT_TIMEOUT,15L);
    auto rc=curl_easy_perform(c);curl_easy_cleanup(c);
    if(rc!=CURLE_OK)return offline;
    auto *root=cJSON_Parse(data.c_str());
    State result=parse(root);cJSON_Delete(root);return result;
}
bool hashOK(const char *path){
    FILE *f=fopen(path,"rb");if(!f)return false;
    mbedtls_sha256_context ctx;mbedtls_sha256_init(&ctx);
    int rc=mbedtls_sha256_starts(&ctx,0);
    unsigned char buf[8192],out[32];size_t n;
    while(!rc && (n=fread(buf,1,sizeof buf,f)))rc=mbedtls_sha256_update(&ctx,buf,n);
    if(!rc && !ferror(f) && ftell(f)==expected)rc=mbedtls_sha256_finish(&ctx,out);
    else rc=-1;
    fclose(f);mbedtls_sha256_free(&ctx);
    if(rc)return false;
    char hex[65];for(int i=0;i<32;i++)snprintf(hex+2*i,3,"%02x",out[i]);
    return digest.substr(7)==hex;
}
State download(){
    std::string meta=std::string(partial)+".sha";
    char old[80]={};
    if(FILE *m=fopen(meta.c_str(),"rb")){fread(old,1,71,m);fclose(m);}
    if(digest!=old){
        remove(partial);
        FILE *m=fopen(meta.c_str(),"wb");if(!m)return interrupted;
        fputs(digest.c_str(),m);fclose(m);
    }
    for(int attempt=0;attempt<2;attempt++){
        FILE *f=fopen(partial,"ab");if(!f)return interrupted;
        fseek(f,0,SEEK_END);long offset=ftell(f);
        if(offset==expected){fclose(f);break;}
        if(offset<0 || offset>expected){fclose(f);remove(partial);continue;}
        CURL *c=request(url.c_str());if(!c){fclose(f);return interrupted;}
        curl_easy_setopt(c,CURLOPT_WRITEFUNCTION,saveChunk);
        curl_easy_setopt(c,CURLOPT_WRITEDATA,f);
        if(offset)curl_easy_setopt(c,CURLOPT_RESUME_FROM_LARGE,(curl_off_t)offset);
        auto rc=curl_easy_perform(c);
        long code=0;curl_easy_getinfo(c,CURLINFO_RESPONSE_CODE,&code);
        curl_easy_cleanup(c);
        if(fclose(f))return interrupted;
        if(offset && (rc==CURLE_RANGE_ERROR || code==416 || code==200)){remove(partial);continue;}
        if(rc!=CURLE_OK)return interrupted;
        break;
    }
    if(!hashOK(partial)){remove(partial);return invalid;}
    remove(package);
    return rename(partial,package)==0?verified:interrupted;
}
int worker(SceSize,void*){
    bool fetch=state==downloading;
    static bool ready=curl_global_init(CURL_GLOBAL_DEFAULT)==0;
    state=ready && network()?(fetch?download():check()):offline;
    return sceKernelExitDeleteThread(0);
}
}
void updateCheck(bool fetch){
    State s=state;
    if(s==checking || s==downloading || s==installing || s==verified)return;
    if(fetch && s!=offer)return;
    progress=0;state=fetch?downloading:checking;
    int id=sceKernelCreateThread("release",worker,0x10000110,512*1024,0,0,nullptr);
    if(id<0 || sceKernelStartThread(id,0,nullptr)<0){
        if(id>=0)sceKernelDeleteThread(id);
        state=offline;
    }
}
bool updateOffered(){
    if(state==verified){
        state=installing;
        season.panel=2;
        if(!hashOK(package)) state=invalid;
        else if(!installVerified()) state=failed;
    }
    return state==offer;
}
void dismissUpdate(){if(state==offer)state=idle;}
std::string updateStatus(){
    switch(state.load()){
        case checking:return "CHECKING...";
        case current:return "UP TO DATE";
        case offline:return "OFFLINE OR CHECK FAILED";
        case offer:return "VERSION "+version+" AVAILABLE - DOWNLOAD?";
        case downloading:return "DOWNLOADING "+std::to_string(progress.load())+"%";
        case interrupted:return "INTERRUPTED - CHECK AGAIN TO RESUME";
        case invalid:return "SHA256 FAILED - UPDATE REJECTED";
        case unavailable:return "NO VERIFIED RELEASE";
        case failed:return "OPEN SOCP00001-UPDATE.VPK IN VITASHELL";
        case verified:case installing:return "INSTALLING...";
        default:return "GITHUB RELEASES";
    }
}
