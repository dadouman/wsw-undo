/*
 * Retour arriere complet pour Wonderland Secret Worlds (version 2)
 *
 * - Retrouve le module Blitz reloge en memoire (ancres + controles).
 * - Redirige les appels du module vers quelques fonctions 3D du moteur
 *   (creation, suppression, cacher/montrer, texture, animation...) afin de :
 *     * suivre l'etat des objets 3D ;
 *     * NE PAS detruire les objets du niveau (caisses, plaques, monstres,
 *       objets, ombres) : ils sont seulement caches, et peuvent revenir.
 * - Memorise tout l'etat du niveau (tous les tableaux numeriques du jeu,
 *   les compteurs, les objets 3D) a chaque pas, et la touche U y revient.
 *
 * Compile en deux variantes :
 *   wsw_undo.dll  (injectee par WSW_Undo_Lancer.ps1)
 *   dinput.dll    (-DPROXY : se charge toute seule, a poser a cote de wswgame.exe)
 */
#include <windows.h>
#include <tlhelp32.h>
#include <stdio.h>
#include <string.h>
#include <stdlib.h>
#include <stdarg.h>
#include <stdint.h>
#include "wsw_offsets.h"
#include "wsw_v2.h"

#define UNDO_VK 0x55     /* touche U */
#define MAXHIST 600
#define HCAP 16384       /* table des objets 3D (puissance de 2) */
#define NARR (sizeof(ARRAYS) / sizeof(ARRAYS[0]))
#define NSC  (sizeof(SCALARS) / sizeof(SCALARS[0]))
#define NPATCH (sizeof(PATCH) / sizeof(PATCH[0]))

typedef unsigned U;
static unsigned char *B;
static void *X[X_COUNT];          /* fonctions du moteur, via les appels du module */

/* fonctions du moteur trouvees dans wswgame.exe (facultatives) */
typedef float (__stdcall *fF2)(int, int);
typedef float (__stdcall *fF3)(int, int, int);
typedef int   (__stdcall *fI1)(int);
typedef void  (__stdcall *fV2)(int, int);
static fF2 EntityPitch, EntityYaw, EntityRoll;
static fF3 GetMatElement;
static fI1 BbGetParent, GetEntityBrush;
static fV2 PaintEntity;

/* signatures (flottants passes bruts, en U) */
typedef void (__stdcall *t5)(int, U, U, U, U);
typedef void (__stdcall *t4)(int, U, U, U);
typedef void (__stdcall *t2)(int, U);
typedef void (__stdcall *t1)(int);
typedef void (__stdcall *t6)(int, U, U, U, U, U);
typedef int  (__stdcall *r1)(int);
typedef int  (__stdcall *r2)(int, int);
typedef int  (__stdcall *r3)(int, int, int);
typedef float (__stdcall *fXYZ)(int, int);
typedef void (__stdcall *fLight)(int, float, float, float);
typedef void (__stdcall *fAmb)(float, float, float);
typedef void (__stdcall *fCap)(void);
#define CALL(i, T) ((T)X[i])

static char logPath[MAX_PATH];
static void logf(const char *fmt, ...)
{
    FILE *f = fopen(logPath, "a");
    if (!f) return;
    SYSTEMTIME t; GetLocalTime(&t);
    fprintf(f, "%02d:%02d:%02d.%03d ", t.wHour, t.wMinute, t.wSecond, t.wMilliseconds);
    va_list a; va_start(a, fmt); vfprintf(f, fmt, a); va_end(a);
    fputc('\n', f); fclose(f);
}

#define G(off)    (*(int *)(B + (off)))
#define ARR(off)  ((int *)(uintptr_t)(U)G(off))
#define A(off, i) (ARR(off)[(i)])

/* ------------------------------------------------------------------ */
/* Suivi des objets 3D                                                  */
/* ------------------------------------------------------------------ */
enum { K_HID = 1, K_ROT = 2, K_SCL = 4, K_ALPHA = 8, K_COL = 16, K_ANIM = 32, K_TEX = 64 /* +idx */ };

typedef struct {
    int h, uid, created, dead, hidden;
    U known;
    int tex[4][2];
    U alpha, col[3], anim[5], rot[3], scl[3];
    int brush;                 /* apparence d'origine (GetEntityBrush), 0 si inconnue */
    float pos[3], rrot[3], rscl[3];
    int hasRot, hasScl;
} Ent;

static Ent *reg;               /* HCAP entrees, h == 0 : libre */
static int nreg, uidc;

static U hsh(int h) { U x = (U)h; x ^= x >> 13; x *= 0x9E3779B1u; return (x >> 8) & (HCAP - 1); }
static Ent *find(int h)
{
    if (!h) return NULL;
    for (U i = hsh(h), n = 0; n < HCAP; i = (i + 1) & (HCAP - 1), n++) {
        if (reg[i].h == h) return &reg[i];
        if (!reg[i].h) return NULL;
    }
    return NULL;
}
static Ent *add(int h, int created)
{
    Ent *e = find(h);
    if (e && !created) return e;
    if (!e) {
        if (nreg > HCAP * 3 / 4) return NULL;
        U i = hsh(h);
        while (reg[i].h) i = (i + 1) & (HCAP - 1);
        e = &reg[i]; nreg++;
    }
    memset(e, 0, sizeof *e);
    e->h = h; e->uid = ++uidc; e->created = created;
    if (created) { e->known = K_HID; e->hidden = 0; }
    return e;
}
static void delEnt(int h)
{
    Ent *e = find(h);
    if (!e) return;
    U i = (U)(e - reg);
    reg[i].h = 0; nreg--;
    /* recompactage (sondage lineaire) */
    for (U j = (i + 1) & (HCAP - 1); reg[j].h; j = (j + 1) & (HCAP - 1)) {
        Ent t = reg[j]; reg[j].h = 0;
        U k = hsh(t.h);
        while (reg[k].h) k = (k + 1) & (HCAP - 1);
        reg[k] = t;
    }
}
static void saveBrush(Ent *e)
{
    if (e && !e->brush && GetEntityBrush) e->brush = GetEntityBrush(e->h);
}

/* ---- remplacants des fonctions du moteur ---- */
static void __stdcall W_Position(int e, U x, U y, U z, U g) { CALL(X_POSITIONENTITY, t5)(e, x, y, z, g); add(e, 0); }
static void __stdcall W_Rotate(int e, U p, U y, U r, U g)
{
    CALL(X_ROTATEENTITY, t5)(e, p, y, r, g);
    Ent *n = add(e, 0);
    if (n && !g) { n->rot[0] = p; n->rot[1] = y; n->rot[2] = r; n->known |= K_ROT; }
    else if (n) n->known &= ~K_ROT;
}
static void __stdcall W_Turn(int e, U p, U y, U r, U g)
{
    CALL(X_TURNENTITY, t5)(e, p, y, r, g);
    Ent *n = add(e, 0);
    if (n && (n->known & K_ROT) && !g) {
        float *a = (float *)n->rot, *b[3] = { (float *)&p, (float *)&y, (float *)&r };
        for (int i = 0; i < 3; i++) a[i] += *b[i];
    } else if (n) n->known &= ~K_ROT;
}
static void __stdcall W_Scale(int e, U x, U y, U z, U g)
{
    CALL(X_SCALEENTITY, t5)(e, x, y, z, g);
    Ent *n = add(e, 0);
    if (n) { n->scl[0] = x; n->scl[1] = y; n->scl[2] = z; n->known |= K_SCL; }
}
static void __stdcall W_Texture(int e, U tex, U frame, U idx)
{
    Ent *n = add(e, 0);
    if (n && !(n->known & (K_TEX << (idx & 3)))) saveBrush(n);
    CALL(X_ENTITYTEXTURE, t4)(e, tex, frame, idx);
    if (n && idx < 4) { n->tex[idx][0] = (int)tex; n->tex[idx][1] = (int)frame; n->known |= K_TEX << idx; }
}
static void __stdcall W_Alpha(int e, U a)
{
    Ent *n = add(e, 0);
    if (n && !(n->known & K_ALPHA)) saveBrush(n);
    CALL(X_ENTITYALPHA, t2)(e, a);
    if (n) { n->alpha = a; n->known |= K_ALPHA; }
}
static void __stdcall W_Color(int e, U r, U g, U b)
{
    Ent *n = add(e, 0);
    if (n && !(n->known & K_COL)) saveBrush(n);
    CALL(X_ENTITYCOLOR, t4)(e, r, g, b);
    if (n) { n->col[0] = r; n->col[1] = g; n->col[2] = b; n->known |= K_COL; }
}
static void __stdcall W_Hide(int e) { CALL(X_HIDEENTITY, t1)(e); Ent *n = add(e, 0); if (n) { n->hidden = 1; n->known |= K_HID; } }
static void __stdcall W_Show(int e) { CALL(X_SHOWENTITY, t1)(e); Ent *n = add(e, 0); if (n) { n->hidden = 0; n->known |= K_HID; } }
static void __stdcall W_Anim(int e, U m, U s, U f, U l, U t)
{
    CALL(X_ANIMATEMD2, t6)(e, m, s, f, l, t);
    Ent *n = add(e, 0);
    if (n) { n->anim[0] = m; n->anim[1] = s; n->anim[2] = f; n->anim[3] = l; n->anim[4] = t; n->known |= K_ANIM; }
}
static void __stdcall W_Free(int e) { delEnt(e); CALL(X_FREEENTITY, t1)(e); }
static void __stdcall W_FreeDefer(int e)
{
    Ent *n = find(e);
    if (!n) n = add(e, 0);
    if (!n) { CALL(X_FREEENTITY, t1)(e); return; }
    CALL(X_HIDEENTITY, t1)(e);       /* cache au lieu de detruire */
    n->dead = 1;
}
static void inherit(Ent *d, int src)
{
    Ent *s = find(src);
    if (!d || !s) return;
    U keep = s->known & ~K_HID;
    memcpy(d->tex, s->tex, sizeof d->tex); d->alpha = s->alpha;
    memcpy(d->col, s->col, sizeof d->col); memcpy(d->rot, s->rot, sizeof d->rot);
    memcpy(d->scl, s->scl, sizeof d->scl); memcpy(d->anim, s->anim, sizeof d->anim);
    d->known |= keep;
}
static int __stdcall W_Copy(int e, int p) { int h = CALL(X_COPYENTITY, r2)(e, p); Ent *n = add(h, 1); inherit(n, e); return h; }
static int __stdcall W_CMesh(int p) { int h = CALL(X_CREATEMESH, r1)(p); add(h, 1); return h; }
static int __stdcall W_CSprite(int p) { int h = CALL(X_CREATESPRITE, r1)(p); add(h, 1); return h; }
static int __stdcall W_CPivot(int p) { int h = CALL(X_CREATEPIVOT, r1)(p); add(h, 1); return h; }
static int __stdcall W_CCube(int p) { int h = CALL(X_CREATECUBE, r1)(p); add(h, 1); return h; }
static int __stdcall W_CSphere(int s, int p) { int h = CALL(X_CREATESPHERE, r2)(s, p); add(h, 1); return h; }
static int __stdcall W_CCyl(int s, int so, int p) { int h = CALL(X_CREATECYLINDER, r3)(s, so, p); add(h, 1); return h; }
static int __stdcall W_CPlane(int s, int p) { int h = CALL(X_CREATEPLANE, r2)(s, p); add(h, 1); return h; }
static int __stdcall W_CopyMesh(int e, int p) { int h = CALL(X_COPYMESH, r2)(e, p); add(h, 1); return h; }

/* meme ordre que W dans gen2.py, + FreeEntity differe */
static void *WRAP[NWRAP] = {
    W_Position, W_Rotate, W_Turn, W_Scale, W_Texture, W_Alpha, W_Color, W_Hide, W_Show, W_Anim, W_Free,
    W_Copy, W_CMesh, W_CSprite, W_CPivot, W_CCube, W_CSphere, W_CCyl, W_CPlane, W_CopyMesh,
    W_FreeDefer
};

/* ------------------------------------------------------------------ */
/* Instantanes                                                          */
/* ------------------------------------------------------------------ */
typedef struct { int rc; U n; U d[]; } Blk;
typedef struct {
    int level, uidmax, nent;
    U arrPtr[NARR];
    Blk *arr[NARR];
    U sc[NSC];
    int sign;
    Ent *ents;
} Snap;

static Snap *hist[MAXHIST];
static int nhist;

static U arrCount(int i)
{
    U off = ARRAYS[i][0], dims = ARRAYS[i][1];
    if (!G(off) || dims < 1 || dims > 3) return 0;
    int n = *(int *)(B + off + 0xC + 4 * (dims - 1));
    return n > 0 && n < 4000000 ? (U)n : 0;
}

static void blkRelease(Blk *b) { if (b && --b->rc == 0) free(b); }
static void freeSnap(Snap *s)
{
    if (!s) return;
    for (U i = 0; i < NARR; i++) blkRelease(s->arr[i]);
    free(s->ents); free(s);
}
static void clearHist(void) { while (nhist) freeSnap(hist[--nhist]); }

static void clearAll(void)
{
    clearHist();
    memset(reg, 0, sizeof(Ent) * HCAP); nreg = 0;
}

static int atRest(void)
{
    if (G(O_VLEVELCOMPLETED) != 0) return 0;
    for (int p = 1; p < 5; p++) {
        if (!A(O_APLAYEREXISTS, p)) continue;
        if (A(O_APLAYERMOVING, p) || A(O_APLAYERDYING, p) || A(O_APLAYERDEAD, p)) return 0;
    }
    int n = G(O_VNOFBOXES);
    for (int i = 0; i < n && i < 1000; i++) if (A(O_ABOXMOVING, i)) return 0;
    return 1;
}

/* l'etat "logique" actuel est-il celui de l'instantane s ? */
static int sameLogicalLive(const Snap *s)
{
    for (U k = 0; k < sizeof(LOGARR) / sizeof(LOGARR[0]); k++) {
        int i = LOGARR[k];
        U n = arrCount(i);
        if (!s->arr[i] || s->arr[i]->n != n) return 0;
        if (memcmp(ARR(ARRAYS[i][0]), s->arr[i]->d, n * 4)) return 0;
    }
    for (U k = 0; k < sizeof(LOGSC) / sizeof(LOGSC[0]); k++)
        if ((U)G(SCALARS[LOGSC[k]]) != s->sc[LOGSC[k]]) return 0;
    return 1;
}

static void readEnt(Ent *e)
{
    int h = e->h;
    e->pos[0] = CALL(X_ENTITYX, fXYZ)(h, 1);
    e->pos[1] = CALL(X_ENTITYY, fXYZ)(h, 1);
    e->pos[2] = CALL(X_ENTITYZ, fXYZ)(h, 1);
    e->hasRot = e->hasScl = 0;
    if (EntityPitch && EntityYaw && EntityRoll) {
        e->rrot[0] = EntityPitch(h, 0); e->rrot[1] = EntityYaw(h, 0); e->rrot[2] = EntityRoll(h, 0);
        e->hasRot = 1;
    }
    if (GetMatElement && BbGetParent && BbGetParent(h) == 0) {
        for (int r = 0; r < 3; r++) {
            float a = GetMatElement(h, r, 0), b = GetMatElement(h, r, 1), c = GetMatElement(h, r, 2);
            e->rscl[r] = __builtin_sqrtf(a * a + b * b + c * c);
        }
        e->hasScl = 1;
    }
}

static Snap *capture(void)
{
    Snap *s = (Snap *)calloc(1, sizeof(Snap));
    if (!s) return NULL;
    const Snap *prev = nhist ? hist[nhist - 1] : NULL;
    s->level = G(O_VCURRENTLEVEL);
    s->uidmax = uidc;
    for (U i = 0; i < NARR; i++) {
        U n = arrCount(i);
        s->arrPtr[i] = (U)G(ARRAYS[i][0]);
        if (!n) continue;
        const int *live = ARR(ARRAYS[i][0]);
        if (prev && prev->arr[i] && prev->arr[i]->n == n && prev->arrPtr[i] == s->arrPtr[i] && !memcmp(prev->arr[i]->d, live, n * 4)) {
            s->arr[i] = prev->arr[i]; s->arr[i]->rc++;
        } else {
            Blk *b = (Blk *)malloc(sizeof(Blk) + n * 4);
            if (!b) { freeSnap(s); return NULL; }
            b->rc = 1; b->n = n; memcpy(b->d, live, n * 4);
            s->arr[i] = b;
        }
    }
    for (U k = 0; k < NSC; k++) s->sc[k] = (U)G(SCALARS[k]);
    s->sign = G(O_VSIGNACTIVE);
    int cam = G(O_VCAMERA);
    if (cam) add(cam, 0);
    s->ents = (Ent *)malloc(sizeof(Ent) * (nreg ? nreg : 1));
    if (!s->ents) { freeSnap(s); return NULL; }
    for (U i = 0; i < HCAP; i++) {
        Ent *e = &reg[i];
        if (!e->h) continue;
        if (!e->dead) readEnt(e);
        s->ents[s->nent++] = *e;
    }
    return s;
}

static int chainBase = -1;   /* instantane du dernier retour arriere, tant que le joueur n'a rien commande */

static void pushSnap(Snap *s)
{
    if (nhist == MAXHIST) {
        freeSnap(hist[0]); memmove(hist, hist + 1, sizeof(Snap *) * (MAXHIST - 1)); nhist--;
        if (chainBase >= 0) chainBase--;
    }
    hist[nhist++] = s;
}

static int feq(U a, U b) { return a == b; }

static void restore(const Snap *t)
{
    /* 1. tableaux et compteurs */
    for (U i = 0; i < NARR; i++) {
        if (!t->arr[i]) continue;
        if ((U)G(ARRAYS[i][0]) != t->arrPtr[i] || arrCount(i) != t->arr[i]->n) { logf("tableau %u modifie, ignore", i); continue; }
        int *live = ARR(ARRAYS[i][0]);
        if (memcmp(live, t->arr[i]->d, t->arr[i]->n * 4)) memcpy(live, t->arr[i]->d, t->arr[i]->n * 4);
    }
    /* panneau : le texte affiche n'est pas restaure, donc si son etat differe,
       on garde l'eclairage actuel (sinon l'ecran reste assombri) */
    int keepLight = (t->sign != 0) != (G(O_VSIGNACTIVE) != 0);
    for (U k = 0; k < NSC; k++) {
        if (keepLight && (strstr(SCNAMES[k], "light") || strstr(SCNAMES[k], "ambient"))) continue;
        G(SCALARS[k]) = (int)t->sc[k];
    }

    /* 2. objets 3D presents dans l'instantane */
    int revived = 0, hidden = 0;
    for (int k = 0; k < t->nent; k++) {
        const Ent *te = &t->ents[k];
        Ent *ce = find(te->h);
        if (!ce || ce->uid != te->uid || te->dead) continue;
        int h = te->h;
        if (ce->dead) {
            ce->dead = 0; revived++;
            if (!((te->known & K_HID) && te->hidden)) CALL(X_SHOWENTITY, t1)(h);
        } else if ((te->known & K_HID) && (ce->known & K_HID) && te->hidden != ce->hidden) {
            if (te->hidden) CALL(X_HIDEENTITY, t1)(h); else CALL(X_SHOWENTITY, t1)(h);
        }
        else if (!(te->known & K_HID) && (ce->known & K_HID) && ce->hidden) {
            CALL(X_SHOWENTITY, t1)(h);   /* etat inconnu dans l'instantane : visible par defaut */
            ce->hidden = 0;
        }
        if (te->known & K_HID) ce->hidden = te->hidden;

        /* apparence : si l'instantane ne connait pas une valeur que l'objet a changee
           depuis, on remet l'apparence d'origine puis les valeurs connues */
        U app = K_ALPHA | K_COL | (0xF * K_TEX);
        if ((ce->known & ~te->known & app) && ce->brush && PaintEntity) {
            PaintEntity(h, ce->brush);
            ce->known &= ~app;
        }
        for (int ix = 0; ix < 4; ix++) {
            U bit = K_TEX << ix;
            if ((te->known & bit) && (!(ce->known & bit) || ce->tex[ix][0] != te->tex[ix][0] || ce->tex[ix][1] != te->tex[ix][1]))
                CALL(X_ENTITYTEXTURE, t4)(h, (U)te->tex[ix][0], (U)te->tex[ix][1], (U)ix);
        }
        if ((te->known & K_ALPHA) && (!(ce->known & K_ALPHA) || !feq(ce->alpha, te->alpha))) CALL(X_ENTITYALPHA, t2)(h, te->alpha);
        if ((te->known & K_COL) && (!(ce->known & K_COL) || memcmp(ce->col, te->col, sizeof te->col)))
            CALL(X_ENTITYCOLOR, t4)(h, te->col[0], te->col[1], te->col[2]);
        if (te->known & K_ANIM) {
            if (!(ce->known & K_ANIM) || memcmp(ce->anim, te->anim, sizeof te->anim))
                CALL(X_ANIMATEMD2, t6)(h, te->anim[0], te->anim[1], te->anim[2], te->anim[3], te->anim[4]);
        } else if (ce->known & K_ANIM) {
            float one = 1.0f, zero = 0.0f;
            CALL(X_ANIMATEMD2, t6)(h, 0, *(U *)&one, 0, 0, *(U *)&zero);
        }
        /* transformation */
        if (te->hasScl) { CALL(X_SCALEENTITY, t5)(h, *(U *)&te->rscl[0], *(U *)&te->rscl[1], *(U *)&te->rscl[2], 0); }
        else if (te->known & K_SCL) CALL(X_SCALEENTITY, t5)(h, te->scl[0], te->scl[1], te->scl[2], 0);
        if (te->hasRot) CALL(X_ROTATEENTITY, t5)(h, *(U *)&te->rrot[0], *(U *)&te->rrot[1], *(U *)&te->rrot[2], 0);
        else if (te->known & K_ROT) CALL(X_ROTATEENTITY, t5)(h, te->rot[0], te->rot[1], te->rot[2], 0);
        { U one = 1; CALL(X_POSITIONENTITY, t5)(h, *(U *)&te->pos[0], *(U *)&te->pos[1], *(U *)&te->pos[2], one); }

        /* l'enregistrement reprend les valeurs de l'instantane */
        int brush = ce->brush;
        U keepHid = ce->known & K_HID; int hid = ce->hidden;
        memcpy(ce->tex, te->tex, sizeof te->tex); ce->alpha = te->alpha;
        memcpy(ce->col, te->col, sizeof te->col); memcpy(ce->anim, te->anim, sizeof te->anim);
        memcpy(ce->rot, te->rot, sizeof te->rot); memcpy(ce->scl, te->scl, sizeof te->scl);
        ce->known = (te->known & ~K_HID) | keepHid | (te->known & K_HID);
        ce->hidden = (te->known & K_HID) ? te->hidden : hid;
        ce->brush = brush ? brush : te->brush;
    }
    /* 3. objets crees apres l'instantane : le jeu ne les connait plus */
    for (U i = 0; i < HCAP; i++) {
        Ent *e = &reg[i];
        if (e->h && e->created && e->uid > t->uidmax && !e->dead) {
            CALL(X_HIDEENTITY, t1)(e->h); e->dead = 1; hidden++;
        }
    }
    /* 4. lumieres et image intermediaire */
    CALL(X_LIGHTCOLOR, fLight)(G(O_VLEVELLIGHT), (float)G(O_VCURRENTLIGHTRED), (float)G(O_VCURRENTLIGHTGREEN), (float)G(O_VCURRENTLIGHTBLUE));
    CALL(X_AMBIENTLIGHT, fAmb)((float)G(O_VCURRENTAMBIENTRED), (float)G(O_VCURRENTAMBIENTGREEN), (float)G(O_VCURRENTAMBIENTBLUE));
    CALL(X_CAPTUREWORLD, fCap)();
    if (revived || hidden) logf("  objets revenus : %d, objets retires : %d", revived, hidden);
}


/* ------------------------------------------------------------------ */
static int keyWasDown, lastLevel = -12345, undos;

/* le joueur donne-t-il un ordre (deplacement, changement de personnage, souris) ? */
static int playerInput(void)
{
    static const int keys[] = { VK_LEFT, VK_RIGHT, VK_UP, VK_DOWN, VK_NUMPAD2, VK_NUMPAD4, VK_NUMPAD6,
        VK_NUMPAD8, VK_RETURN, VK_SPACE, VK_LBUTTON, VK_RBUTTON, 'W', 'A', 'S', 'D' };
    for (U i = 0; i < sizeof(keys) / sizeof(keys[0]); i++)
        if (GetAsyncKeyState(keys[i]) & 0x8000) return 1;
    return 0;
}

static void tick(void)
{
    if (G(O_VGAMEPHASE) != 1) return;
    int level = G(O_VCURRENTLEVEL);
    if (level != lastLevel) { clearHist(); chainBase = -1; lastLevel = level; logf("niveau %d", level); }
    if (!nhist) chainBase = -1;

    static int refreshTick;
    if (atRest() && (!nhist || !sameLogicalLive(hist[nhist - 1]))) {
        Snap *s = capture();
        if (s) pushSnap(s);
        refreshTick = 0;
    } else if (nhist == 1 && chainBase < 0 && atRest() && ++refreshTick >= 15) {
        /* premier etat du niveau : il a ete pris pendant le survol d'introduction (camera vue
           du dessus). Tant que rien n'a change, on le remplace par l'etat actuel pour que U
           ramene a la camera normale et non au survol. */
        refreshTick = 0;
        Snap *s = capture();
        if (s) { freeSnap(hist[0]); hist[0] = s; }
    }

    HWND fg = GetForegroundWindow(); DWORD pid = 0;
    if (fg) GetWindowThreadProcessId(fg, &pid);
    int fgOk = pid == GetCurrentProcessId();
    /* le joueur reprend la main : la serie de retours arriere est terminee */
    if (fgOk && chainBase >= 0 && playerInput()) chainBase = -1;

    int down = (GetAsyncKeyState(UNDO_VK) & 0x8000) != 0;
    int pressed = down && !keyWasDown && fgOk;
    keyWasDown = down;
    if (!pressed) return;
    if (!nhist || G(O_VLEVELCOMPLETED) > 1) { MessageBeep(MB_ICONHAND); return; }

    int target;
    if (chainBase >= 0 && chainBase < nhist) {
        /* U enchaines : toujours un cran plus loin que le precedent, quoi qu'il se soit passe
           entre-temps (mort, missile, objets qui bougent tout seuls) */
        target = chainBase - 1;
        if (target < 0) target = 0;   /* deja au debut : on y revient encore */
    } else {
        target = (atRest() && sameLogicalLive(hist[nhist - 1])) ? nhist - 2 : nhist - 1;
        if (target < 0) { MessageBeep(MB_ICONHAND); return; }
    }
    restore(hist[target]);
    while (nhist - 1 > target) freeSnap(hist[--nhist]);
    if (target == 0 && chainBase == 0) MessageBeep(MB_ICONHAND);   /* debut du niveau atteint */
    chainBase = target;
    undos++;
    logf("retour arriere -> etat %d (objets suivis : %d)", target, nreg);
}

typedef int (__stdcall *fUpd)(void);
static fUpd OrigUpdateGame;
static int __stdcall HookUpdateGame(void) { tick(); return OrigUpdateGame(); }

/* debut/fin de niveau : on oublie tout (les objets vont etre detruits / recrees) */
void *OrigStart, *OrigEnd;
void __cdecl onLevelBoundary(void) { clearAll(); lastLevel = -12345; }
__attribute__((naked)) void HookStartLevel(void) { __asm__("call _onLevelBoundary\n\tjmp *_OrigStart"); }
__attribute__((naked)) void HookEndLevel(void)   { __asm__("call _onLevelBoundary\n\tjmp *_OrigEnd"); }

/* ------------------------------------------------------------------ */
/* Localisation du module                                               */
/* ------------------------------------------------------------------ */
static int hexval(char c) { return c <= '9' ? c - '0' : (c | 32) - 'a' + 10; }
static int readable(unsigned char *a, SIZE_T len)
{
    unsigned char *end = a + len;
    while (a < end) {
        MEMORY_BASIC_INFORMATION m;
        if (!VirtualQuery(a, &m, sizeof m)) return 0;
        if (m.State != MEM_COMMIT || !m.Protect || (m.Protect & (PAGE_NOACCESS | PAGE_GUARD))) return 0;
        a = (unsigned char *)m.BaseAddress + m.RegionSize;
    }
    return 1;
}
static unsigned char *findModule(void)
{
    static unsigned char pat[64];
    for (U a = 0; a < sizeof(ANCHORS) / sizeof(ANCHORS[0]); a++) {
        int n = (int)strlen(ANCHORS[a].hex) / 2;
        for (int i = 0; i < n; i++) pat[i] = (unsigned char)(hexval(ANCHORS[a].hex[2 * i]) * 16 + hexval(ANCHORS[a].hex[2 * i + 1]));
        MEMORY_BASIC_INFORMATION m;
        unsigned char *p = (unsigned char *)0x10000;
        while (VirtualQuery(p, &m, sizeof m)) {
            unsigned char *rb = (unsigned char *)m.BaseAddress; SIZE_T rs = m.RegionSize;
            int ok = m.State == MEM_COMMIT && m.Protect && !(m.Protect & (PAGE_NOACCESS | PAGE_GUARD));
            if (ok && rs >= (SIZE_T)n)
                for (SIZE_T i = 0; i + n <= rs; i++) {
                    if (rb[i] != pat[0] || memcmp(rb + i, pat, n)) continue;
                    if (rb + i == pat) continue;
                    unsigned char *cand = rb + i - ANCHORS[a].off;
                    if (cand < (unsigned char *)0x10000 || !readable(cand, MOD_SIZE)) continue;
                    int good = 1;
                    for (U v = 0; v < sizeof(VALID) / sizeof(VALID[0]); v++)
                        if (*(U *)(cand + VALID[v][0]) != (U)(uintptr_t)(cand + VALID[v][1])) { good = 0; break; }
                    if (good) return cand;
                }
            unsigned char *next = rb + rs;
            if (next <= p) break;
            p = next;
        }
    }
    return NULL;
}
static void *callTarget(U site) { return (void *)(B + site + 4 + *(int *)(B + site)); }

/* ---- fonctions du moteur dans wswgame.exe, par leur nom ----
   Le moteur enregistre chaque commande par : push fonction ; push "Nom%args" ; call */
static unsigned char *exeLo, *exeHi;
static void *runtimeFnIn(const char *name, unsigned char *lo, unsigned char *hi);
static void *runtimeFn(const char *name)
{
    unsigned char *img = exeLo;
    IMAGE_NT_HEADERS *nt = (IMAGE_NT_HEADERS *)(img + ((IMAGE_DOS_HEADER *)img)->e_lfanew);
    IMAGE_SECTION_HEADER *sec = IMAGE_FIRST_SECTION(nt);
    for (int i = 0; i < nt->FileHeader.NumberOfSections; i++) {
        unsigned char *lo = img + sec[i].VirtualAddress, *hi = lo + sec[i].Misc.VirtualSize;
        if (!readable(lo, hi - lo)) continue;
        void *f = runtimeFnIn(name, lo, hi);
        if (f) return f;
    }
    return NULL;
}
static void *runtimeFnIn(const char *name, unsigned char *lo, unsigned char *hi)
{
    size_t ln = strlen(name);
    for (unsigned char *p = lo; p + ln + 1 < hi; p++) {
        if (*p != (unsigned char)name[0] || memcmp(p, name, ln)) continue;
        unsigned char nx = p[ln];
        if (nx != '%' && nx != '#' && nx != '$' && nx != 0) continue;
        unsigned char *s = p;
        if (s > lo && (s[-1] == '%' || s[-1] == '#' || s[-1] == '$')) s--;
        if (s > lo && s[-1] != 0) continue;
        U sa = (U)(uintptr_t)s;
        IMAGE_NT_HEADERS *nt = (IMAGE_NT_HEADERS *)(exeLo + ((IMAGE_DOS_HEADER *)exeLo)->e_lfanew);
        unsigned char *clo = exeLo + nt->OptionalHeader.BaseOfCode, *chi = clo + nt->OptionalHeader.SizeOfCode;
        if (!readable(clo, chi - clo)) return NULL;
        for (unsigned char *q = clo + 6; q + 4 < chi; q++) {
            if (*(U *)q != sa || q[-1] != 0x68 || q[-6] != 0x68) continue;
            unsigned char *f = (unsigned char *)(uintptr_t)*(U *)(q - 5);
            if (f >= exeLo && f < exeHi) return f;
        }
    }
    return NULL;
}
static void findRuntime(void)
{
    void *pe = runtimeFn("PositionEntity");
    if (pe != X[X_POSITIONENTITY]) {
        logf("table du moteur non reconnue (%p / %p) : relecture rotation/taille desactivee", pe, X[X_POSITIONENTITY]);
        return;
    }
    EntityPitch = (fF2)runtimeFn("EntityPitch");
    EntityYaw = (fF2)runtimeFn("EntityYaw");
    EntityRoll = (fF2)runtimeFn("EntityRoll");
    GetMatElement = (fF3)runtimeFn("GetMatElement");
    BbGetParent = (fI1)runtimeFn("GetParent");
    GetEntityBrush = (fI1)runtimeFn("GetEntityBrush");
    PaintEntity = (fV2)runtimeFn("PaintEntity");
    logf("moteur : Pitch=%p Yaw=%p Roll=%p GetMatElement=%p BbGetParent=%p GetEntityBrush=%p PaintEntity=%p",
         EntityPitch, EntityYaw, EntityRoll, GetMatElement, BbGetParent, GetEntityBrush, PaintEntity);
}

/* ---- pose des redirections, jeu suspendu ---- */
static HANDLE susp[256]; static int nsusp;
static void suspendOthers(void)
{
    HANDLE sn = CreateToolhelp32Snapshot(TH32CS_SNAPTHREAD, 0);
    if (sn == INVALID_HANDLE_VALUE) return;
    THREADENTRY32 te; te.dwSize = sizeof te;
    DWORD me = GetCurrentThreadId(), pid = GetCurrentProcessId();
    if (Thread32First(sn, &te)) do {
        if (te.th32OwnerProcessID != pid || te.th32ThreadID == me || nsusp >= 256) continue;
        HANDLE h = OpenThread(THREAD_SUSPEND_RESUME, FALSE, te.th32ThreadID);
        if (h) { if (SuspendThread(h) != (DWORD)-1) susp[nsusp++] = h; else CloseHandle(h); }
    } while (Thread32Next(sn, &te));
    CloseHandle(sn);
}
static void resumeOthers(void) { while (nsusp) { HANDLE h = susp[--nsusp]; ResumeThread(h); CloseHandle(h); } }

static void setCall(U site, void *dst)   /* site = position du rel32 */
{
    *(int *)(B + site) = (int)((unsigned char *)dst - (B + site + 4));
}

static DWORD WINAPI worker(LPVOID unused)
{
    (void)unused;
    reg = (Ent *)calloc(HCAP, sizeof(Ent));
    if (!reg) { logf("ERREUR : memoire"); return 0; }
    for (int tries = 0; !B; tries++) {
        B = findModule();
        if (!B) Sleep(tries < 600 ? 50 : 1000);
    }
    logf("module trouve a 0x%08X", (U)(uintptr_t)B);

    {
        unsigned char *img = (unsigned char *)GetModuleHandleA(NULL);
        IMAGE_NT_HEADERS *nt = (IMAGE_NT_HEADERS *)(img + ((IMAGE_DOS_HEADER *)img)->e_lfanew);
        exeLo = img; exeHi = img + nt->OptionalHeader.SizeOfImage;
    }
    /* attendre que le chargeur du jeu ait fini de reloger le module (adresses stables) */
    for (;;) {
        void *Y[X_COUNT]; int ok = 1;
        for (int i = 0; i < X_COUNT; i++) X[i] = callTarget(EXTSITE[i]);
        Sleep(300);
        for (int i = 0; i < X_COUNT; i++) {
            Y[i] = callTarget(EXTSITE[i]);
            if (Y[i] != X[i] || ((unsigned char *)Y[i] >= B && (unsigned char *)Y[i] < B + MOD_SIZE)) ok = 0;
        }
        if (ok) break;
    }
    for (U i = 0; i < NPATCH; i++) {
        int id = (int)PATCH[i][1];
        int ext = id == NWRAP - 1 ? X_FREEENTITY : id;
        if (callTarget(PATCH[i][0]) != X[ext]) { logf("ERREUR : appel inattendu en 0x%X, rien n'est modifie", PATCH[i][0]); return 0; }
    }
    if (B[CALL_UPDATEGAME] != 0xE8 || callTarget(CALL_UPDATEGAME + 1) != (void *)(B + O_FUPDATEGAME)) { logf("ERREUR : _fupdategame"); return 0; }
    for (U i = 0; i < sizeof(CALL_STARTLEVEL) / 4; i++) if (callTarget(CALL_STARTLEVEL[i]) != B + O_FSTARTLEVEL) { logf("ERREUR : _fstartlevel"); return 0; }
    for (U i = 0; i < sizeof(CALL_ENDLEVEL) / 4; i++) if (callTarget(CALL_ENDLEVEL[i]) != B + O_FENDLEVEL) { logf("ERREUR : _fendlevel"); return 0; }
    findRuntime();

    OrigUpdateGame = (fUpd)(B + O_FUPDATEGAME);
    OrigStart = B + O_FSTARTLEVEL; OrigEnd = B + O_FENDLEVEL;
    DWORD old;
    VirtualProtect(B, MOD_SIZE, PAGE_EXECUTE_READWRITE, &old);
    suspendOthers();
    /* si le jeu est deja dans un niveau, l'historique partira de maintenant */
    for (U i = 0; i < NPATCH; i++) setCall(PATCH[i][0], WRAP[PATCH[i][1]]);
    for (U i = 0; i < sizeof(CALL_STARTLEVEL) / 4; i++) setCall(CALL_STARTLEVEL[i], HookStartLevel);
    for (U i = 0; i < sizeof(CALL_ENDLEVEL) / 4; i++) setCall(CALL_ENDLEVEL[i], HookEndLevel);
    setCall(CALL_UPDATEGAME + 1, HookUpdateGame);
    FlushInstructionCache(GetCurrentProcess(), B, MOD_SIZE);
    resumeOthers();
    logf("retour arriere actif (v2), %u redirections", (U)NPATCH);
    MessageBeep(MB_OK);
    return 0;
}

/* ------------------------------------------------------------------ */
#ifdef PROXY
/* dinput.dll de remplacement : transmet tout a la vraie DLL de Windows */
static HMODULE realDI;
typedef HRESULT (WINAPI *fDICEx)(HINSTANCE, DWORD, REFIID, LPVOID *, LPUNKNOWN);
__declspec(dllexport) HRESULT WINAPI DirectInputCreateEx(HINSTANCE h, DWORD v, REFIID r, LPVOID *o, LPUNKNOWN u)
{
    if (!realDI) {
        char p[MAX_PATH]; GetSystemDirectoryA(p, MAX_PATH); strcat(p, "\\dinput.dll");
        realDI = LoadLibraryA(p);
    }
    fDICEx f = realDI ? (fDICEx)GetProcAddress(realDI, "DirectInputCreateEx") : NULL;
    if (!f) { logf("ERREUR : dinput.dll de Windows introuvable"); return E_FAIL; }
    return f(h, v, r, o, u);
}
typedef HRESULT (WINAPI *fDIC)(HINSTANCE, DWORD, LPVOID *, LPUNKNOWN);
__declspec(dllexport) HRESULT WINAPI DirectInputCreateA(HINSTANCE h, DWORD v, LPVOID *o, LPUNKNOWN u)
{
    if (!realDI) { char p[MAX_PATH]; GetSystemDirectoryA(p, MAX_PATH); strcat(p, "\\dinput.dll"); realDI = LoadLibraryA(p); }
    fDIC f = realDI ? (fDIC)GetProcAddress(realDI, "DirectInputCreateA") : NULL;
    return f ? f(h, v, o, u) : E_FAIL;
}
#endif

BOOL WINAPI DllMain(HINSTANCE h, DWORD reason, LPVOID r)
{
    (void)r;
    if (reason == DLL_PROCESS_ATTACH) {
        DisableThreadLibraryCalls(h);
        GetModuleFileNameA(h, logPath, MAX_PATH);
        char *s = strrchr(logPath, '\\');
        if (s) strcpy(s + 1, "wsw_undo.log"); else strcpy(logPath, "wsw_undo.log");
        logf("--- retour arriere v2 charge ---");
        CloseHandle(CreateThread(NULL, 0, worker, NULL, 0, NULL));
    }
    return TRUE;
}
