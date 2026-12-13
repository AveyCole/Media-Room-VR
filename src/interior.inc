#include "canvas.h"
#include <string.h>
typedef struct {V3 p;Q4 q;} Case;
typedef struct { GfxVtx *v; int nv, cv; uint32_t *ix; int ni, ci; } MB;
static void mb_face(MB *m, V3 c, V3 ax, V3 ay, V3 n, Col col, const float uv[4]) {
	if (vdot(vcross(ax, ay), n) < 0) ax = vmul(ax, -1);
	if (m->nv + 4 > m->cv) { m->cv = m->cv ? m->cv * 2 : 4096; m->v = realloc(m->v, m->cv * sizeof(GfxVtx)); }
	if (m->ni + 6 > m->ci) { m->ci = m->ci ? m->ci * 2 : 6144; m->ix = realloc(m->ix, m->ci * sizeof(uint32_t)); }
	V3 p[4] = { vsub(vsub(c, ax), ay), vsub(vadd(c, ax), ay), vadd(vadd(c, ax), ay), vadd(vsub(c, ax), ay) };
	float u0 = uv ? uv[0] : 0, v0 = uv ? uv[1] : 0, u1 = uv ? uv[2] : 1, v1 = uv ? uv[3] : 1;
	float t[4][2] = { { u0, v1 }, { u1, v1 }, { u1, v0 }, { u0, v0 } };
	for (int i = 0; i < 4; i++) {
		GfxVtx *o = &m->v[m->nv + i];
		o->p[0] = p[i].x; o->p[1] = p[i].y; o->p[2] = p[i].z;
		o->n[0] = n.x; o->n[1] = n.y; o->n[2] = n.z;
		o->t[0] = t[i][0]; o->t[1] = t[i][1];
		o->c[0] = col.r; o->c[1] = col.g; o->c[2] = col.b; o->c[3] = 0;
	}
	static const int IX[6] = { 0, 1, 2, 0, 2, 3 };
	for (int i = 0; i < 6; i++) m->ix[m->ni + i] = (uint32_t)(m->nv + IX[i]);
	m->nv += 4; m->ni += 6;
}
// a box (centre, half sizes along a frame's axes); skip: bit per face not to make (+x -x +y -y +z -z)
static void mb_box(MB *m, V3 c, Q4 q, V3 hs, Col col, int skip) {
	V3 X = qrot(q, v3(1, 0, 0)), Y = qrot(q, v3(0, 1, 0)), Z = qrot(q, v3(0, 0, 1));
	V3 ax[3] = { vmul(X, hs.x), vmul(Y, hs.y), vmul(Z, hs.z) }, nn[3] = { X, Y, Z };
	for (int a = 0; a < 3; a++) for (int s = 0; s < 2; s++) {
		if (skip & (1 << (a * 2 + s))) continue;
		V3 n = s ? vmul(nn[a], -1) : nn[a];
		V3 fc = vadd(c, s ? vmul(ax[a], -1) : ax[a]);
		mb_face(m, fc, ax[(a + 1) % 3], ax[(a + 2) % 3], n, col, NULL);
	}
}
static void mb_wbox(MB *m, float x, float y, float z, float sx, float sy, float sz, uint32_t hex) {
	mb_box(m, v3(x, y, z), qident(), v3(sx / 2, sy / 2, sz / 2), hexcol(hex, 1), 0);
}
// Rounded upholstery. Project gridded box faces onto a softened inner core.
static void upholstered(MB *m,Case *chair,V3 at,V3 size,float radius,float tilt,uint32_t color){
 Q4 q=qmul(chair->q,qaxis(v3(1,0,0),tilt));
 V3 mid=vadd(chair->p,qrot(chair->q,at));
 float h[]={size.x*.5f,size.y*.5f,size.z*.5f};
 for(int face=0;face<6;face++){
  int z=face/2,x=(z+1)%3,y=(z+2)%3;
  float sign=face%2?1:-1;
  for(int a=0;a<9;a++)for(int b=0;b<9;b++){
   mb_face(m,mid,v3(1,0,0),v3(0,1,0),v3(0,0,1),hexcol(color,1),NULL);
   for(int k=0;k<4;k++){
    float p[3],n[3];
    int i=a+(k==1||k==2),j=b+(k>=2);
    p[z]=sign*h[z];
    p[x]=sign*(i<5?-h[x]+radius*i*.25f:h[x]-radius*(9-i)*.25f);
    p[y]=j<5?-h[y]+radius*j*.25f:h[y]-radius*(9-j)*.25f;
    for(int l=0;l<3;l++){float r=clampf(p[l],radius-h[l],h[l]-radius);n[l]=p[l]-r;p[l]=r;}
    V3 normal=qrot(q,vnorm(v3(n[0],n[1],n[2])));
    V3 point=vadd(mid,vadd(qrot(q,v3(p[0],p[1],p[2])),vmul(normal,radius)));
    GfxVtx *v=m->v+m->nv-4+k;
    memcpy(v->p,&point,12);memcpy(v->n,&normal,12);
   }
  }
 }
}
static int decor[2],sofa[2],posters[2];
static int bake(MB *m){
 int id=gfx_mesh_create(m->v,m->nv,m->ix,m->ni);
 free(m->v);free(m->ix);return id;
}
static void furnish(int cinema){
 MB shell={0},seats={0};Case c={.p={0,0,1.65f},.q=qident()};
 unsigned leather=cinema?0x602a38:0x894f35,dark=cinema?0x321620:0x57311e;
 #define PAD(x,y,z,w,h,d,r,t,col) upholstered(&seats,&c,v3(x,y,z),v3(w,h,d),r,t,col)
 #define B(x,y,z,w,h,d,col) mb_wbox(&shell,x,y,z,w,h,d,col)
 PAD(0,.23f,0,2.4f,.282f,.911f,.075f,0,dark);
 PAD(0,.71f,.338f,2.43f,.728f,.26f,.10f,.105f,dark);
 for(int i=-1;i<=1;i++){
  float x=i*.677f;
  PAD(x,.437f,-.106f,.677f,.181f,.768f,.073f,-.036f,leather);
  PAD(x,.789f,.172f,.672f,.581f,.228f,.11f,.16f,leather);
  PAD(x,.432f,-.491f,.54f,.006f,.006f,.0029f,0,cinema?0x9b5951:0xc28956);
  if(cinema)PAD(x,1.082f,.19f,.575f,.235f,.226f,.09f,.09f,dark);
  for(int a=-1;a<=1;a+=2)PAD(x+.145f*a,.78f,.057f,.031f,.031f,.012f,.006f,0,dark);
 }
 for(int a=-1;a<=1;a+=2){
  PAD(a*1.124f,.45f,0,.224f,.588f,.974f,.102f,0,dark);
  PAD(a*1.125f,.71f,-.025f,.258f,.169f,.975f,.08f,-.036f,leather);
  if(!cinema){
   c.q=qmul(qaxis(v3(0,1,0),-.29f*a),qaxis(v3(0,0,1),-.21f*a));
   c.p=v3(.808f*a,.721f,1.56f);
   PAD(0,0,0,.389f,.389f,.17f,.082f,.27f,a==1?0xc39253:0x265759);
   c.q=qident();c.p=v3(0,0,1.65f);
  }
  for(int j=-1;j<=1;j+=2)B(a*1.066f,.058f,1.65f+j*.35f,.115f,.116f,.11f,0x25170e);
  if(cinema){
   // Pleated proscenium and acoustic slats with champagne inlay.
   for(int j=0;j<28;j++){
    float u=j*.045f;
    mb_box(&shell,v3(a*(1.89f+u),1.386f,-2.675f+.036f*cosf(j*1.8f)),qaxis(v3(0,1,0),a*.6f*sinf(j*1.8f)),v3(.034f,1.35f,.051f),hexcol(j%3==0?0x671f30:0x421323,1),0);
   }
   for(int j=0;j<35;j++){
    float z=-2.52f+j*.163f;
    B(a*3.256f,1.35f,z,.066f,2.63f,.047f,j%7==0?0xad8754:0x372c34);
   }
   B(a*3.16f,2.646f,.20f,.28f,.208f,6,0x201a24);
   B(a*3.107f,.135f,.2f,.143f,.253f,6,0x261d22);
  }else{
   B(a*3.233f,2.677f,.20f,.12f,.146f,6,0x43281a);
   for(int j=-1;j<=1;j++){
    float x=a*(1.56f+j*.228f);
    B(x,1.31f,3.138f,.218f,.079f,.115f,0x684432);
    for(int k=0;k<5;k++)B(x,1.383f+k*.058f,3.122f,.186f,.054f,.143f,k%2?0x152129:0x552a21);
   }
  }
 }
 if(cinema){
  for(int i=-6;i<=6;i++)B(i*.47f,1.44f,3.126f,.43f,2.39f,.115f,i%2==0?0x1a202b:0x252030);
  B(0,2.632f,-2.66f,6.5f,.195f,.27f,0x251921);
  B(0,2.628f,2.96f,6.54f,.215f,.44f,0x251921);
  B(0,2.48f,2.55f,.486f,.194f,.388f,0x23242b);
  B(0,2.657f,2.55f,.075f,.19f,.075f,0x2c2b32);
 }else{
  for(int i=-2;i<=2;i++)B(i*1.32f,2.736f,.2f,.024f,.024f,6,0x675849);
  for(int j=0;j<5;j++)B(0,2.735f,-2.2f+1.2f*j,6.6f,.024f,.019f,0x675849);
 }
 decor[cinema]=bake(&shell);sofa[cinema]=bake(&seats);
 #undef PAD
 #undef B
}
static void print_art(int k){
 enum { W=384,H=576 };
 static uint32_t px[W*H];
 Canvas c={px,W,H};
 for(int j=0;j<H;j++)for(int i=0;i<W;i++){
  float x=(i-192)/192.f,y=j/576.f;
  unsigned v=k?0x122638:0x261c31;
  if(y<.73f)v=k?0x387e89:0xc76347;
  if(x*x+9*(y-.39f)*(y-.39f)<.31f)v=k?0xfbc578:0xf1c47c;
  for(int n=0;n<5;n++)if(y>.445f+n*.073f+.077f*sinf(5*x+n*3)+.018f*cosf(24*x+n))
    v=(k?0x397487:0xa34440)-n*(k?0x09141a:0x210904);
  px[j*W+i]=rgb(v);
 }
 cv_text(&c,k?"BLUE HOUR":"WESTBOUND",192,454,4,rgb(0xf8e8c5),1);
 cv_text(&c,k?"THE NORTH COAST":"A DESERT STORY",192,523,2,rgb(0xe3ba81),1);
 posters[k]=gfx_tex_create(W,H,px,false);
}
