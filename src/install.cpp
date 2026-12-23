#include "internal.h"
#include <minizip/unzip.h>
#include <psp2/io/stat.h>
#include <psp2/kernel/processmgr.h>
#include <psp2/sysmodule.h>
#include <psp2/promoterutil.h>
namespace {
constexpr auto root=SAVE "stage";
const std::string prefix=std::string(root)+"/";
bool titleOK(){
    unsigned char data[8192];
    FILE *f=fopen((prefix+"sce_sys/param.sfo").c_str(),"rb");
    if(!f)return false;
    size_t n=fread(data,1,sizeof data,f);fclose(f);
    if(n<20 || n==sizeof data || memcmp(data,"\0PSF",4))return false;
    auto read=[&](size_t i,int len=4){uint32_t x=0;memcpy(&x,data+i,len);return size_t(x);};
    size_t keys=read(8),values=read(12),count=read(16);
    if(keys>=n || values>=n || count>(n-20)/16)return false;
    bool found=false;
    for(size_t i=0;i<count;i++){
        size_t j=20+i*16,key=keys+read(j,2),off=read(j+12);
        if(key>=n || off>=n-values)return false;
        if(n-key>=9 && !memcmp(data+key,"TITLE_ID",9)){
            if(found || n-values-off<10 || memcmp(data+values+off,"SOCP00001",10))return false;
            found=true;
        }
    }
    return found;
}
bool extract(unzFile z,std::vector<std::string>& paths){
    std::set<std::string> seen;
    uint64_t remaining=96*1024*1024;
    int rc=unzGoToFirstFile(z);
    while(rc==UNZ_OK){
        char name[192]={};unz_file_info64 info{};
        if(unzGetCurrentFileInfo64(z,&info,name,sizeof name,nullptr,0,nullptr,0)!=UNZ_OK ||
           info.size_filename>=sizeof name || info.size_filename!=strlen(name) ||
           info.uncompressed_size>remaining || paths.size()>512)return false;
        std::string file(name);
        if(file.empty() || file.find("..")!=std::string::npos ||
           file.find_first_not_of("abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789-._/")!=std::string::npos ||
           !(file=="eboot.bin" || file=="cacert.pem" || file=="sce_sys/param.sfo" ||
             file=="sce_sys/icon0.png" || file.rfind("sce_sys/livearea/contents/",0)==0 ||
             file.rfind("soccerphydata/",0)==0) || !seen.insert(file).second)return false;
        remaining-=info.uncompressed_size;
        if(unzOpenCurrentFile(z)!=UNZ_OK)return false;
        paths.push_back(prefix+file);
        FILE *f=fopen(paths.back().c_str(),"wb");
        if(!f){unzCloseCurrentFile(z);return false;}
        unsigned char buf[16384];int got;uint64_t total=0;
        while((got=unzReadCurrentFile(z,buf,sizeof buf))>0){
            total+=got;
            if(total>info.uncompressed_size || fwrite(buf,1,got,f)!=size_t(got))break;
        }
        int err=fclose(f);int crc=unzCloseCurrentFile(z);
        if(err || crc || got!=0 || total!=info.uncompressed_size)return false;
        rc=unzGoToNextFile(z);
    }
    return rc==UNZ_END_OF_LIST_OF_FILE && seen.count("eboot.bin") && seen.count("cacert.pem")
        && seen.count("soccerphydata/scene.txt") && seen.count("sce_sys/icon0.png") && titleOK();
}
bool promote(){
    unsigned args[]={0x180000,~0u,~0u,1,~0u,~0u};
    int result=-1;SceSysmoduleOpt opt{};
    opt.flags=sizeof opt;opt.result=&result;opt.unused[0]=opt.unused[1]=-1;
    auto paf=SCE_SYSMODULE_INTERNAL_PAF;
    auto mod=SCE_SYSMODULE_INTERNAL_PROMOTER_UTIL;
    if(sceSysmoduleLoadModuleInternalWithArg(paf,sizeof args,args,&opt)<0)return false;
    bool ok=false;
    if(sceSysmoduleLoadModuleInternal(mod)>=0){
        if(scePromoterUtilityInit()>=0){
            ok=scePromoterUtilityPromotePkgWithRif(root,1)==0;
            scePromoterUtilityExit();
        }
        sceSysmoduleUnloadModuleInternal(mod);
    }
    sceSysmoduleUnloadModuleInternalWithArg(paf,0,nullptr,&opt);
    return ok;
}
}
bool installVerified(){
    // Only reuse this bubble's existing installer metadata. Never replace another title.
    FILE *h=fopen("app0:sce_sys/package/head.bin","rb");
    if(!h)return false;
    unsigned char header[8192];size_t n=fread(header,1,sizeof header,h);
    bool valid=feof(h) && n>64;fclose(h);
    if(!valid || sceIoMkdir(root,0777)<0)return false;
    const char *dirs[]={"sce_sys","sce_sys/package","sce_sys/livearea","sce_sys/livearea/contents","soccerphydata"};
    for(auto d:dirs)sceIoMkdir((prefix+d).c_str(),0777);
    std::vector<std::string> paths;
    auto z=unzOpen(SAVE "update.vpk");
    bool ok=z && extract(z,paths);
    if(z)unzClose(z);
    if(ok){
        paths.push_back(prefix+"sce_sys/package/head.bin");
        FILE *out=fopen(paths.back().c_str(),"wb");
        if(out){
            size_t written=fwrite(header,1,n,out);
            if(fclose(out)==0 && written==n && promote()){
                sceKernelExitProcess(0);
                return true;
            }
        }
    }
    for(auto &file:paths)remove(file.c_str());
    for(int i=4;i>=0;i--)sceIoRmdir((prefix+dirs[i]).c_str());
    sceIoRmdir(root);
    return false;
}
