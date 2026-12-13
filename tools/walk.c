#include <EGL/egl.h>
#include <GLES3/gl3.h>
#include <unistd.h>
#include <stdio.h>
#include "world.h"
#include "gfx.h"
#include "bridge.c"
#include "world.c"
int main(int argc,char **argv){
 EGLDisplay d=eglGetDisplay(EGL_DEFAULT_DISPLAY);eglInitialize(d,0,0);
 EGLint a[]={EGL_SURFACE_TYPE,EGL_PBUFFER_BIT,EGL_RENDERABLE_TYPE,EGL_OPENGL_ES3_BIT,EGL_RED_SIZE,8,EGL_DEPTH_SIZE,24,EGL_NONE},n;
 EGLConfig cfg;eglChooseConfig(d,a,&cfg,1,&n);
 int still=argc>1,w=still?1920:1280,ht=still?1080:720;
 EGLint surf[]={EGL_WIDTH,w,EGL_HEIGHT,ht,EGL_NONE},c[]={EGL_CONTEXT_CLIENT_VERSION,3,EGL_NONE};
 EGLSurface s=eglCreatePbufferSurface(d,cfg,surf);
 EGLContext ctx=eglCreateContext(d,cfg,EGL_NO_CONTEXT,c);
 if(!eglMakeCurrent(d,s,s,ctx)||!gfx_init())return 1;
 glViewport(0,0,w,ht);gfx_set_encode(1);
 world_init();
 // Fictional shelves and listings only. The capture never contacts a server.
 const char *names[]={"DEEP SUMMER","RADIO CITY","VIOLET HOURS","SOFT HORIZON","CORAL BAY","THE LAST BUS","GOLD DUST","CLOUD FOREST","EMBER","LOW LIGHT","COLD VALLEY","FOUND SOUND","HURON","LAKE EFFECT","HUSH","THE OPERATOR","WESTBOUND","STILL WATER","FIVE MINUTES","JUNE","AFTERGLOW","NIGHT TRAIN","SLOW BURN","THE VIEW"};
 const char *channels[]={"101 Night Cinema","102 City Life","103 Coast","104 After Dark","105 Archive","106 Travel"};
 char listings[6][1024];
 for(int i=0;i<6;i++){
    int used=snprintf(listings[i],1024,"8:12 PM   %d / 6",i+1);
    for(int j=0;j<6;j++) used+=snprintf(listings[i]+used,1024-used,"|%c%d|%s|%s|%d:%02d PM %s",
      i==j?'*':'-',65-j*9,channels[j],names[j],j<3?8:9,(30+j*10)%60,names[j+6]);
 }
 g_itemCount=48;g_st.libraryDirty=true;g_st.authState=3;
 for(int i=0;i<48;i++){
  MediaItem *it=g_items+i;it->index=i;it->isSeason=i>=24;
  strcpy(it->title,names[(i+i/24*7)%24]);snprintf(it->subtitle,64,i<24?"CINEMA  /  %04d":"SEASON %02d",i<24?1975+i:i%4+1);
 }
 FILE *pcm=fopen("sound.pcm","wb");
 static unsigned char px[1920*1080*4];int16_t samples[2560];
 for(int i=0;i<600;i++){
  if(still && i%100!=45 && i!=268)continue;
  float u=i%100/100.f,b=u*u*(3-2*u);
  V3 eye=v3(.62f-b,1.46f,1.4f-.65f*b),aim=v3(-.17f,1.22f,-1.91f);
  if(i>=100){eye=v3(-.56f,1.47f,.61f-b*.72f);aim=v3(-2.03f,1.51f-.38f*b,-.46f);}
  if(i>=200){eye=v3(-.56f+.72f*b,1.22f,-.16f-.33f*b);aim=v3(-.09f,.81f,-1.42f);}
  if(i>=300){eye=v3(1.45f-.87f*b,1.24f,-.52f);aim=v3(.12f,1.05f,1.71f);}
  if(i>=400){if(room_current()==0)room_next();eye=v3(-.96f+1.43f*b,1.45f,.93f);aim=v3(0,1.41f,-2.12f);}
  if(i>=400){float a=clampf((i-400)/80.f,0,1);a=a*a*(3-2*a);
    eye=v3(-.61f+.61f*a,1.44f+.13f*a,1.15f-1.2f*a);aim=v3(0,1.57f,-2.24f);}
  if(i>=553){eye=v3(-1.15f+1.33f*b,1.13f,-.22f);aim=v3(.05f,1.13f,1.98f);}
  if(i>=174&&i<211){
    if(i==174)sfx_play(SFX_GRAB);
    V3 src;Q4 rot;shelf_slot_pose(0,8,&src,&rot);
    float a=clampf((i-174)/32.f,0,1);a=a*a*(3-2*a);
    W.heldHand=-1;W.heldMediaIdx=8;W.heldSlot=8;W.heldShelf=0;W.tapeState=TAPE_HELD;
    W.heldPos=vadd(vmul(src,1-a),vmul(v3(-.62f,.96f,-.78f),a));
    W.heldRot=qslerp(rot,qaxis(v3(0,1,0),.62f),a);
  }
  if(i==211|| (still&&i==245)){
   W.heldMediaIdx=W.insertedMediaIdx=8;W.heldShelf=W.insertedShelf=0;W.insertedSlot=W.heldSlot=8;
   W.flyFromP=v3(-.62f,.96f,-.78f);W.flyFromR=qaxis(v3(0,1,0),.62f);
   W.tapeState=TAPE_INSERTING;W.flyT=still?.38f:0;sfx_play(SFX_INSERT);
  }
  if(i==267)trigger_eject();
  HandIn hands[2]={0};Haptic hp[2]={0};
  for(int j=0;j<3;j++)world_update(.013333333f,v3(0,1.5,0),qident(),hands,hp);
  if(i<400&&(i%6==3||i==0))update_tv_ui_tex();
  if(i>=400){
    W.dimFactor=.30f;
    W.guide=true;
    int sel=i<455?0:(i-455)/24+1;
    strcpy(W.rows,listings[sel>5?5:sel]);
    update_tv_ui_tex();
  }
  world_audio(samples,1280);fwrite(samples,4,1280,pcm);
  V3 d=vsub(eye,aim);
  Q4 pose=qmul(qaxis(v3(0,1,0),atan2f(d.x,d.z)),qaxis(v3(1,0,0),-asinf(d.y/vlen(d))));
  glClear(GL_COLOR_BUFFER_BIT|GL_DEPTH_BUFFER_BIT);
  gfx_begin_eye(mfrustum(-.78,.78,-.43875,.43875,.025,65),mview(eye,pose),eye);
  world_render();glReadPixels(0,0,w,ht,GL_RGBA,GL_UNSIGNED_BYTE,px);
  for(int n=0;n<w*ht;n++){px[n*3]=px[n*4];px[n*3+1]=px[n*4+1];px[n*3+2]=px[n*4+2];}
  fwrite(px,1,w*ht*3,stdout);
 }
 fclose(pcm);return 0;
}