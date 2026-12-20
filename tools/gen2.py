import pickle,struct,bisect,collections
code,(syms,rel,ab)=pickle.load(open('mod.pkl','rb'))
S=dict(syms)
fs=sorted((o,n) for n,o in syms if n.startswith('_f')); fo=[o for o,n in fs]
def fn(o): return fs[bisect.bisect(fo,o)-1][1][2:]
excl=lambda f: (f in {'endlevel','setup','createparticle','controlparticles','addletter','displaytext','centertext','startsign','controlsigns','stopsign','checksigns','playmysound','playsinglesound','getactivewindow','loadsounds','setupfont','loadstyletextures','savegamestate','loadgamestate','maingameloop'}
   or f.startswith(('menu','startmenu','endmenu','mapscreen','startmapscreen','endmapscreen','storyscreen','startstoryscreen','endstoryscreen','ending','startending','endending','endbkg','myload','load','save','create' if False else 'zz')))
W=['_fpositionentity','_frotateentity','_fturnentity','_fscaleentity','_fentitytexture','_fentityalpha','_fentitycolor','_fhideentity','_fshowentity','_fanimatemd2','_ffreeentity',
   '_fcopyentity','_fcreatemesh','_fcreatesprite','_fcreatepivot','_fcreatecube','_fcreatesphere','_fcreatecylinder','_fcreateplane','_fcopymesh']
DEFER={'killplayer','cleanupboxes','killbreakaway','killswitcher','cleanupfireballs','killmonster','cleanupmonsters','cleanupitems'}
sites=[]; cnt=collections.Counter()
for n,o in rel:
    if n in W:
        f=fn(o)
        assert code[o-1]==0xE8,(n,hex(o))
        if excl(f): continue
        wid=W.index(n)
        if n=='_ffreeentity' and f in DEFER: wid=len(W)  # FreeEntity differe
        sites.append((o,wid)); cnt[(n,f)]+=1
sites.sort()
# premier site de chaque externe (pour retrouver l'adresse)
first={}
for n,o in sorted(rel,key=lambda x:x[1]):
    first.setdefault(n,o)
need=W+['_fentityx','_fentityy','_fentityz','_flightcolor','_fambientlight','_fcaptureworld']
internal=collections.defaultdict(list)
for n,o in rel:
    if n in('_fstartlevel','_fendlevel'): internal[n].append(o); assert code[o-1]==0xE8
arrs=[]
for n,o in sorted(syms,key=lambda x:x[1]):
    if n.startswith('_a'):
        et,dims=struct.unpack_from('<2i',code,o+4)
        if et in(1,2): arrs.append((o,dims,n))
SC=('levelcompleted levelcompletedtimer bothcompleted currentlevelscore focusswitchtimer cameradx camerady cameradz cameradstep freecamerax freecameraz '
 'currentlightred currentlightgreen currentlightblue targetlightred targetlightgreen targetlightblue lightchangespeed currentambientred currentambientgreen currentambientblue '
 'targetambientred targetambientgreen targetambientblue ambientchangespeed finalgateanim lightningtimer nofbonuscoins nofboxers nofboxes nofbreakaways nofbuttons nofcannons '
 'nofcrystals nofelectros noffireballs noffish nofitems noflasergates nofmonsters nofpillars nofspikes nofswitchers playerforestmap playergoldstars playerpeeguespass playerqookiesmap playerrainbowstars').split()
h=['// genere par gen2.py','#define NWRAP %d'%(len(W)+1)]
h.append('static const unsigned EXTSITE[] = {'+','.join('0x%X'%first[n] for n in need)+'};')
h.append('enum { '+', '.join('X_'+n[2:].upper() for n in need)+', X_COUNT };')
h.append('static const unsigned PATCH[][2] = {'+','.join('{0x%X,%d}'%s for s in sites)+'};')
h.append('static const unsigned CALL_STARTLEVEL[] = {'+','.join('0x%X'%o for o in internal['_fstartlevel'])+'};')
h.append('static const unsigned CALL_ENDLEVEL[] = {'+','.join('0x%X'%o for o in internal['_fendlevel'])+'};')
h.append('#define O_FSTARTLEVEL 0x%X'%S['_fstartlevel']); h.append('#define O_FENDLEVEL 0x%X'%S['_fendlevel'])
h.append('static const unsigned ARRAYS[][2] = {'+','.join('{0x%X,%d}'%(o,d) for o,d,n in arrs)+'};')
h.append('static const unsigned SCALARS[] = {'+','.join('0x%X'%S['_v'+s] for s in SC)+'};')
for s in ['_vmaptime','_vnofitems','_vnofmonsters','_vnofbreakaways','_aitemdead','_amonsterdead','_aboxdead','_aboxentity','_aboxtype']:
    h.append('#define O_%s 0x%X'%(s[1:].upper(),S[s]))
open('wsw_v2.h','w').write('\n'.join(h)+'\n')
print(len(sites),'sites', len(arrs),'arrays', internal)
for k,v in sorted(cnt.items()): print(k,v,end='; ')
LOG=['playerexists','focusonplayer','playerx','playery','boxx','boxy','boxdead','maptile','maptile2','itemdead','buttonactive','lasergateactive']
ao=[o for o,d,n in arrs]
logi=[ao.index(S['_a'+n]) for n in LOG]
lsc=[i for i,s in enumerate(SC) if s.startswith(('nof','player'))]
with open('wsw_v2.h','a') as f:
    f.write('static const int LOGARR[] = {'+','.join(map(str,logi))+'};\n')
    f.write('static const int LOGSC[] = {'+','.join(map(str,lsc))+'};\n')
    f.write('#define SC_MAPTIME_EXCLUDED 1\n')
    f.write('static const char *SCNAMES[] = {'+','.join('"%s"'%s for s in SC)+'};\n')
