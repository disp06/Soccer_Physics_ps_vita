# Exports Soccer Physics' Unity scene (SceneMain = level0) plus tk2d sprite
# collection and font into simple text files the Vita engine reads.
import UnityPy, json, math, sys, os
from UnityPy.helpers.TypeTreeGenerator import TypeTreeGenerator

D = sys.argv[1]           # Soccer_Physics_Data/
OUT = sys.argv[2]         # output data dir
os.makedirs(OUT, exist_ok=True)

env = UnityPy.load(D)
g = TypeTreeGenerator("4.5.2f1"); g.load_local_dll_folder(os.path.join(D, 'Managed'))
env.typetree_generator = g

files = {a.name: a for a in env.assets}
lvl = files['level0']
ext = [None] + [e.path for e in lvl.externals]

def resolve(af, pptr):
    fid, pid = pptr['m_FileID'], pptr['m_PathID']
    if pid == 0: return None
    if fid == 0: return af.objects.get(pid)
    target = files.get(os.path.basename(af.externals[fid-1].path))
    return target.objects.get(pid) if target else None

def matname(af, pptr):
    o = resolve(af, pptr)
    if o is None: return None
    d = o.read_typetree()
    return (d['m_Name'], d['friction'], d['bounciness'])

objs = {pid: o for pid, o in lvl.objects.items()}
tt = {}
def T(pid):
    if pid not in tt: tt[pid] = objs[pid].read_typetree()
    return tt[pid]

tags = {0: 'Untagged', 5: 'MainCamera'}
TAGLIST = ["Ground", "Ball", "P1", "P2", "LevelBounds", "SkinP1", "SkinP1G", "SkinP2", "SkinP2G", "DJFix", "", "", "", "", "", "GuideIOS", "GuidePC", "GT", "GTBB", ""]
for i, n in enumerate(TAGLIST): tags[20000+i] = n or ('tag%d' % i)

# transforms
trans = {}   # transform pid -> go pid
gos = {}
for pid, o in objs.items():
    if o.type.name == 'GameObject':
        d = T(pid)
        comps = []
        for c in d['m_Component']:
            cp = c[1] if isinstance(c, (list, tuple)) else (c.get('component') or c.get('second'))
            comps.append(cp['m_PathID'])
        gos[pid] = (d, comps)
        for cid in comps:
            if objs[cid].type.name == 'Transform': trans[cid] = pid

order = []
idx_of_go = {}
def visit(tpid, parent_idx):
    gopid = trans[tpid]
    idx = len(order); idx_of_go[gopid] = idx
    order.append((gopid, tpid, parent_idx))
    for ch in T(tpid)['m_Children']:
        visit(ch['m_PathID'], idx)

roots = [t for t in trans if T(t)['m_Father']['m_PathID'] == 0]
for r in roots: visit(r, -1)

rb_idx = {}  # rigidbody pid -> node idx
for gopid, tpid, p in order:
    for cid in gos[gopid][1]:
        if objs[cid].type.name == 'Rigidbody2D': rb_idx[cid] = idx_of_go[gopid]

def nm(s): return s.replace(' ', '_') if s else '_'
def f(x): return '%.6g' % x
lines = []
for gopid, tpid, parent in order:
    d, comps = gos[gopid]
    t = T(tpid)
    q = t['m_LocalRotation']; p = t['m_LocalPosition']; s = t['m_LocalScale']
    rz = math.degrees(2*math.atan2(q['z'], q['w']))
    if abs(q['x']) > 1e-4 or abs(q['y']) > 1e-4:
        # x/y rotation: treat 180 deg about y as x-mirror
        print('WARN xy-rot', d['m_Name'], q, file=sys.stderr)
    lines.append('N %d %s %s %d %d %s %s %s %s %s %s %s' % (parent, nm(d['m_Name']), tags.get(d['m_Tag'], 'Untagged'),
                 d['m_Layer'], 1 if d['m_IsActive'] else 0, f(p['x']), f(p['y']), f(p['z']), f(rz), f(s['x']), f(s['y']), f(s['z'])))
    sorting = 0
    for cid in comps:
        if objs[cid].type.name == 'MeshRenderer':
            sorting = T(cid).get('m_SortingOrder', 0)
    for cid in comps:
        o = objs[cid]; ty = o.type.name
        try: cd = T(cid)
        except Exception as e:
            print('ERR', ty, e, file=sys.stderr); continue
        if cd.get('m_Enabled', 1) in (0, False): continue
        if ty == 'MonoBehaviour':
            sc = o.read().m_Script.read().m_Name
            if sc == 'tk2dSprite':
                c = cd['_color']; k = cd['_scale']
                lines.append('S %d %s %s %s %s %s %s %d' % (cd['_spriteId'], f(c['r']), f(c['g']), f(c['b']), f(c['a']), f(k['x']), f(k['y']), sorting))
            elif sc == 'tk2dTextMesh':
                dd = cd['data']; c = dd['color']; k = dd['scale']
                txt = dd['text'].replace('\\', '\\\\').replace('\n', '\\n')
                lines.append('T %d %s %s %s %s %s %s %d %s %s %d %s' % (dd['anchor'], f(k['x']), f(k['y']), f(c['r']), f(c['g']), f(c['b']), f(c['a']),
                             dd['inlineStyling'], f(dd['lineSpacing']), f(dd['spacing']), sorting, txt))
            else:
                lines.append('M %s' % sc)
        elif ty == 'Rigidbody2D':
            lines.append('R %s %s %s %s %d %d %d' % (f(cd['m_Mass']), f(cd['m_LinearDrag']), f(cd['m_AngularDrag']), f(cd['m_GravityScale']),
                         int(cd['m_FixedAngle']), int(cd['m_IsKinematic']), cd['m_CollisionDetection']))
        elif ty in ('BoxCollider2D', 'CircleCollider2D', 'PolygonCollider2D'):
            m = matname(lvl, cd['m_Material'])
            mn = m[0] if m else 'none'; fr = m[1] if m else 0.4; bo = m[2] if m else 0.0
            head = 'C %s %d %s %s %s' % (ty[0], int(cd['m_IsTrigger']), mn, f(fr), f(bo))
            if ty[0] == 'B':
                lines.append(head + ' %s %s %s %s' % (f(cd['m_Center']['x']), f(cd['m_Center']['y']), f(cd['m_Size']['x']), f(cd['m_Size']['y'])))
            elif ty[0] == 'C':
                lines.append(head + ' %s %s %s' % (f(cd['m_Center']['x']), f(cd['m_Center']['y']), f(cd['m_Radius'])))
            else:
                for path in cd['m_Poly']['m_Paths']:
                    lines.append(head + ' %d ' % len(path) + ' '.join('%s %s' % (f(v['x']), f(v['y'])) for v in path))
        elif ty == 'HingeJoint2D':
            cb = cd['m_ConnectedRigidBody']['m_PathID']
            mo = cd['m_Motor']; li = cd['m_AngleLimits']
            lines.append('H %d %s %s %s %s %d %s %s %d %s %s %d' % (rb_idx.get(cb, -1), f(cd['m_Anchor']['x']), f(cd['m_Anchor']['y']),
                         f(cd['m_ConnectedAnchor']['x']), f(cd['m_ConnectedAnchor']['y']), int(cd['m_UseMotor']), f(mo['m_MotorSpeed']),
                         f(mo['m_MaximumMotorForce']), int(cd['m_UseLimits']), f(li['m_LowerAngle']), f(li['m_UpperAngle']), int(cd['m_CollideConnected'])))
        elif ty == 'SpringJoint2D':
            cb = cd['m_ConnectedRigidBody']['m_PathID']
            lines.append('J %d %s %s %s %s %s %s %s %d' % (rb_idx.get(cb, -1), f(cd['m_Anchor']['x']), f(cd['m_Anchor']['y']),
                         f(cd['m_ConnectedAnchor']['x']), f(cd['m_ConnectedAnchor']['y']), f(cd['m_Distance']), f(cd['m_DampingRatio']),
                         f(cd['m_Frequency']), int(cd['m_CollideConnected'])))
        elif ty == 'Animator':
            ctrl = resolve(lvl, cd['m_Controller'])
            lines.append('A %s' % (nm(ctrl.read().m_Name) if ctrl else '_'))
        elif ty == 'Camera':
            lines.append('K %s' % f(cd['orthographic size']))

open(os.path.join(OUT, 'scene.txt'), 'w').write('\n'.join(lines) + '\n')
print('nodes', len(order), 'lines', len(lines))

# Physics2D layer collision matrix
md = files['mainData']
for o in md.objects.values():
    if o.type.name == 'Physics2DSettings':
        m = o.read_typetree()['m_LayerCollisionMatrix']
        open(os.path.join(OUT, 'layers.txt'), 'w').write(' '.join(str(x) for x in m) + '\n')

# sprite collection + font
sa = files['sharedassets0.assets']
for o in sa.objects.values():
    if o.type.name == 'MonoBehaviour':
        sc = o.read().m_Script.read().m_Name
        d = o.read_typetree()
        if sc == 'tk2dSpriteCollectionData':
            L = []
            for i, s in enumerate(d['spriteDefinitions']):
                pos = ' '.join('%s %s' % (f(v['x']), f(v['y'])) for v in s['positions'])
                uv = ' '.join('%s %s' % (f(v['x']), f(v['y'])) for v in s['uvs'])
                L.append('%d %s %s %s' % (i, s['name'], pos, uv))
            open(os.path.join(OUT, 'sprites.txt'), 'w').write('\n'.join(L) + '\n')
        elif sc == 'tk2dFontData':
            L = ['%s' % f(d['lineHeight'])]
            chars = d['chars']
            for i, c in enumerate(chars):
                if c['advance'] == 0 and c['p1']['x'] == 0 and c['p0']['x'] == 0: continue
                L.append('%d %s %s %s %s %s %s %s %s %s %d' % (i, f(c['p0']['x']), f(c['p0']['y']), f(c['p1']['x']), f(c['p1']['y']),
                         f(c['uv0']['x']), f(c['uv0']['y']), f(c['uv1']['x']), f(c['uv1']['y']), f(c['advance']), int(c['flipped'])))
            open(os.path.join(OUT, 'font.txt'), 'w').write('\n'.join(L) + '\n')

# textures + audio
for o in sa.objects.values():
    if o.type.name == 'Texture2D':
        t = o.read(); t.image.save(os.path.join(OUT, t.m_Name + '.png'))
for o in files['resources.assets'].objects.values():
    if o.type.name == 'AudioClip':
        a = o.read()
        for n, b in a.samples.items(): open(os.path.join(OUT, n), 'wb').write(b)
print('done')
