#ifndef IMGUI_NET_H
#define IMGUI_NET_H
// Network layer with staged diagnostics + 3-level fallback.
//  L1: HTTPS via DNS resolution
//  L2: HTTPS via hardcoded IP (skip DNS, keep SNI for the WAF)
//  L3: plain HTTP via hardcoded IP (no TLS at all -- for devices where
//      system BoringSSL is missing/broken, e.g. many virtual devices)
#include <dlfcn.h>
#include <cstdio>
#include <cstring>
#include <string>
#include <cstdint>
#include <vector>
#include <chrono>

#include <sys/types.h>
#include <sys/socket.h>
#include <netinet/in.h>
#include <arpa/inet.h>
#include <netdb.h>
#include <unistd.h>
#include <fcntl.h>
#include <errno.h>
#include <poll.h>
#include <ctime>
#include <pthread.h>
#include <android/dlext.h>

typedef struct ssl_ctx_st SSL_CTX;
typedef struct ssl_st SSL;
typedef struct ssl_method_st SSL_METHOD;

struct SSLBind {
    void* libssl=nullptr; void* libcrypto=nullptr;
    // ---- required ----
    const SSL_METHOD* (*TLS_client_method)(void)=nullptr;
    SSL_CTX* (*SSL_CTX_new)(const SSL_METHOD*)=nullptr;
    SSL* (*SSL_new)(SSL_CTX*)=nullptr;
    int (*SSL_set_fd)(SSL*,int)=nullptr;
    int (*SSL_connect)(SSL*)=nullptr;
    int (*SSL_write)(SSL*,const void*,int)=nullptr;
    int (*SSL_read)(SSL*,void*,int)=nullptr;
    // ---- optional (missing on some Android 10 Conscrypt builds) ----
    void (*SSL_CTX_free)(SSL_CTX*)=nullptr;
    void (*SSL_free)(SSL*)=nullptr;
    long (*SSL_ctrl)(SSL*,int,long,void*)=nullptr;
    unsigned long (*SSL_get_error)(const SSL*,int)=nullptr;
    void (*SSL_CTX_set_verify)(SSL_CTX*,int,void*)=nullptr;
    // SNI: preferred over SSL_ctrl (real exported symbol)
    long (*SSL_set_tlsext_host_name)(SSL*,const char*)=nullptr;
    int (*SSL_CTX_set_max_proto_version)(SSL_CTX*,int)=nullptr;
    bool ok=false;
    bool tried=false;     // LoadSSL has already been attempted
    char err[160]="";
    char missing[160]="";   // names of missing REQUIRED symbols
};

// Open a shared library. Android 10 introduced linker namespaces: a plain
// dlopen() may fail or resolve nothing for libraries that live in the
// "default" namespace. android_dlopen_ext with ANDROID_DLEXT_USE_NAMESPACE
// lets us ask for it explicitly.
static void* OpenLib(const char* path){
    // 1) plain dlopen with the full path
    void* h=dlopen(path,RTLD_NOW|RTLD_LOCAL);
    if(h) return h;
    // 2) dlopen by soname: the linker then searches every namespace the
    //    process can see. This is how Conscrypt's libssl.so is normally found
    //    on Android 10, where path-based loads can hit linker namespace rules.
    if(strchr(path,'/')){
        const char* base=strrchr(path,'/');
        base++;
        void* h2=dlopen(base,RTLD_NOW|RTLD_LOCAL);
        if(h2) return h2;
    }
    return nullptr;
}

static bool LoadSSL(SSLBind& s){
    if(s.ok) return true;
    // Do not retry dlopen forever: on a device without libssl.so this would
    // leak a handle on every single request.
    if(s.tried){
        return false;
    }
    s.tried=1;
    const char* sslPaths[]={"/system/lib64/libssl.so","/apex/com.android.conscrypt/lib64/libssl.so",
                            "/system/lib/libssl.so","/apex/com.android.conscrypt/lib32/libssl.so",
                            "/system/lib64/libssl.so","libssl.so"};
    const char* cryPaths[]={"/system/lib64/libcrypto.so","/apex/com.android.conscrypt/lib64/libcrypto.so",
                            "/system/lib/libcrypto.so","/apex/com.android.conscrypt/lib32/libcrypto.so","libcrypto.so"};
    for(auto p:sslPaths){ s.libssl=OpenLib(p); if(s.libssl) break; }
    for(auto p:cryPaths){ s.libcrypto=OpenLib(p); if(s.libcrypto) break; }
    if(!s.libssl){ snprintf(s.err,sizeof(s.err),"找不到 libssl.so (已尝试 system/lib64 与 apex)"); return false; }
    #define BIND(member,name) s.member=(decltype(s.member))dlsym(s.libssl,name)
    BIND(TLS_client_method,"TLS_client_method");
    BIND(SSL_CTX_new,"SSL_CTX_new");
    BIND(SSL_new,"SSL_new");
    BIND(SSL_set_fd,"SSL_set_fd");
    BIND(SSL_connect,"SSL_connect");
    BIND(SSL_write,"SSL_write");
    BIND(SSL_read,"SSL_read");
    BIND(SSL_CTX_free,"SSL_CTX_free");
    BIND(SSL_free,"SSL_free");
    BIND(SSL_ctrl,"SSL_ctrl");
    BIND(SSL_get_error,"SSL_get_error");
    BIND(SSL_CTX_set_verify,"SSL_CTX_set_verify");
    BIND(SSL_set_tlsext_host_name,"SSL_set_tlsext_host_name");
    BIND(SSL_CTX_set_max_proto_version,"SSL_CTX_set_max_proto_version");
    #undef BIND
    // Only these are truly required for a working TLS client.
    const char* need[]={"TLS_client_method","SSL_CTX_new","SSL_new","SSL_set_fd",
                        "SSL_connect","SSL_write","SSL_read",nullptr};
    s.missing[0]=0;
    for(int i=0;need[i];i++){
        void* p=nullptr;
        if(!strcmp(need[i],"TLS_client_method")) p=(void*)s.TLS_client_method;
        else if(!strcmp(need[i],"SSL_CTX_new")) p=(void*)s.SSL_CTX_new;
        else if(!strcmp(need[i],"SSL_new")) p=(void*)s.SSL_new;
        else if(!strcmp(need[i],"SSL_set_fd")) p=(void*)s.SSL_set_fd;
        else if(!strcmp(need[i],"SSL_connect")) p=(void*)s.SSL_connect;
        else if(!strcmp(need[i],"SSL_write")) p=(void*)s.SSL_write;
        else if(!strcmp(need[i],"SSL_read")) p=(void*)s.SSL_read;
        if(!p){
            size_t l=strlen(s.missing);
            snprintf(s.missing+l,sizeof(s.missing)-l,"%s%s",l?",":"",need[i]);
        }
    }
    s.ok = s.missing[0]==0;
    if(!s.ok) snprintf(s.err,sizeof(s.err),"libssl.so缺少必需符号:%s",s.missing);
    return s.ok;
}

#define SSL_CTRL_SET_TLSEXT_HOSTNAME 55
#define TLSEXT_NAMETYPE_host_name 0

// ---- diagnostic result ----
#define NET_MAX_STEPS 8
struct NetStep {
    char name[40];        // 步骤名
    char detail[120];     // 详情
    int  ok;              // 1成功 0失败 2跳过 3未测
    int  ms;              // 耗时
};
struct NetDiag {
    NetStep steps[NET_MAX_STEPS];
    int  nsteps=0;
    int  total_ms=0;
    bool running=false;
    bool done=false;
    bool success=false;
    char summary[200]="未检测";
};
static void DiagReset(NetDiag& d){ memset(d.steps,0,sizeof(d.steps)); d.nsteps=0; d.total_ms=0; d.running=false; d.done=false; d.success=false; snprintf(d.summary,sizeof(d.summary),"未检测"); }
static void DiagAdd(NetDiag& d,const char* name,const char* detail,int ok,int ms){
    if(d.nsteps>=NET_MAX_STEPS) return;
    NetStep& s=d.steps[d.nsteps++];
    snprintf(s.name,sizeof(s.name),"%s",name);
    snprintf(s.detail,sizeof(s.detail),"%s",detail);
    s.ok=ok; s.ms=ms;
    d.total_ms+=ms;
}

static void ConnTimeout(int fd,int ms){
    struct timeval tv; tv.tv_sec=ms/1000; tv.tv_usec=(ms%1000)*1000;
    setsockopt(fd,SOL_SOCKET,SO_RCVTIMEO,&tv,sizeof(tv));
    setsockopt(fd,SOL_SOCKET,SO_SNDTIMEO,&tv,sizeof(tv));
}
static long NowMs(){
    return (long)std::chrono::duration_cast<std::chrono::milliseconds>(
        std::chrono::steady_clock::now().time_since_epoch()).count();
}

// connect to an explicit IP (no DNS). port as string.
static int ConnectIP(const char* ip,int port,int timeoutMs,char* err,size_t errLen){
    struct sockaddr_in sa; memset(&sa,0,sizeof(sa));
    sa.sin_family=AF_INET; sa.sin_port=htons((uint16_t)port);
    if(inet_pton(AF_INET,ip,&sa.sin_addr)!=1){ if(err) snprintf(err,errLen,"IP格式错误 %s",ip); return -1; }
    int fd=socket(AF_INET,SOCK_STREAM,0);
    if(fd<0){ if(err) snprintf(err,errLen,"socket失败 errno=%d",errno); return -1; }
    ConnTimeout(fd,timeoutMs);
    if(connect(fd,(struct sockaddr*)&sa,sizeof(sa))!=0){
        if(err) snprintf(err,errLen,"TCP连接失败(%s:%d) %s",ip,port,strerror(errno));
        close(fd); return -1;
    }
    return fd;
}

// resolve host to IPs with a hard timeout. Android's getaddrinfo can block
// for 30s when DNS is unreachable, which is exactly the "phone freezes 30s"
// symptom. So we run it in a helper thread and abandon it if it is too slow.
struct ResolveJob {
    pthread_t th;
    char host[128];
    char ips[4][40];
    int  nips=0;
    int  done=0;
    pthread_mutex_t mu=PTHREAD_MUTEX_INITIALIZER;
};
static void* ResolveThread(void* arg){
    ResolveJob* j=(ResolveJob*)arg;
    char ips[4][40]; int n=0;
    struct addrinfo hints,*res=nullptr; memset(&hints,0,sizeof(hints));
    hints.ai_family=AF_INET; hints.ai_socktype=SOCK_STREAM;
    if(getaddrinfo(j->host,"443",&hints,&res)==0 && res){
        for(struct addrinfo* a=res;a && n<4;a=a->ai_next){
            if(a->ai_family!=AF_INET) continue;
            inet_ntop(AF_INET,&((struct sockaddr_in*)a->ai_addr)->sin_addr,ips[n],40);
            n++;
        }
        freeaddrinfo(res);
    }
    pthread_mutex_lock(&j->mu);
    memcpy(j->ips,ips,sizeof(ips)); j->nips=n; j->done=1;
    pthread_mutex_unlock(&j->mu);
    return nullptr;
}
// returns IP count; times out after timeoutMs (worker thread is detached & abandoned)
static int ResolveHost(const char* host,char ips[][40],int maxIp,int* timedOut){
    ResolveJob job;                       // mutex member is initialized by ctor
    snprintf(job.host,sizeof(job.host),"%s",host);
    if(timedOut) *timedOut=0;
    if(pthread_create(&job.th,nullptr,ResolveThread,&job)!=0) return 0;
    pthread_detach(job.th);
    long deadline=NowMs()+4000;
    while(NowMs()<deadline){
        pthread_mutex_lock(&job.mu);
        int d=job.done; int n=job.nips;
        pthread_mutex_unlock(&job.mu);
        if(d){
            for(int i=0;i<n && i<maxIp;i++) memcpy(ips[i],job.ips[i],40);
            return n;
        }
        usleep(50000);
    }
    if(timedOut) *timedOut=1;   // DNS too slow -> skip it, go straight to hardcoded IPs
    return 0;
}

// raw plain-HTTP request over an already connected fd. Returns body or -1.
static int HttpPlain(int fd,const char* host,const char* path,const char* method,
                     const std::string& body,std::string& out,char* err,size_t errLen){
    std::string req;
    req+=method; req+=" "; req+=path; req+=" HTTP/1.1\r\n";
    req+="Host: "; req+=host; req+="\r\n";
    req+="User-Agent: Mozilla/5.0 (Linux; Android 10)\r\n";
    req+="Accept: */*\r\n";
    if(!strcmp(method,"POST")){
        req+="Content-Type: application/x-www-form-urlencoded\r\n";
        char cl[64]; snprintf(cl,sizeof(cl),"Content-Length: %zu\r\n",body.size());
        req+=cl;
    }
    req+="Connection: close\r\n\r\n";
    req+=body;
    size_t sent=0;
    while(sent<req.size()){
        ssize_t w=send(fd,req.data()+sent,req.size()-sent,MSG_NOSIGNAL);
        if(w<=0){ if(err) snprintf(err,errLen,"HTTP发送失败 errno=%d",errno); return -1; }
        sent+=(size_t)w;
    }
    std::string raw; char buf[8192]; ssize_t n;
    while((n=recv(fd,buf,sizeof(buf),0))>0) raw.append(buf,(size_t)n);
    size_t he=raw.find("\r\n\r\n");
    if(he==std::string::npos){ if(err) snprintf(err,errLen,"HTTP响应格式异常"); return -1; }
    int code=atoi(raw.c_str()+raw.find(' ')+1);
    out=raw.substr(he+4);
    // NOTE: do NOT strip the trailing newline. For /api/cmd the body is
    // "<seq>\n<base64>" and the newline is the protocol separator -- removing
    // it made the device side report "格式异常(0)" for every empty command.
    while(!out.empty()&&(out.back()=='\r')) out.pop_back();
    if(code!=200){ if(err) snprintf(err,errLen,"HTTP %d",code); return -1; }
    if(out.find("<html")!=std::string::npos||out.find("DOCTYPE")!=std::string::npos){
        if(err) snprintf(err,errLen,"返回HTML(被WAF拦截?)"); return -1;
    }
    return 0;
}

// TLS request over an already connected fd.
// maxVersion: 0 = default (TLS1.3 allowed), 1 = force TLS1.2 (old devices)
// Shared SSL_CTX. Creating one per request leaks badly on devices where
// SSL_CTX_free is missing, so we create it once and reuse it everywhere.
static SSL_CTX* g_shared_ctx=nullptr;

static int HttpsOverFd(SSLBind& s,int fd,const char* host,const char* path,const char* method,
                       const std::string& body,std::string& out,char* err,size_t errLen,int maxVersion=0){
    // Guard: only the truly required symbols must be present. Optional ones
    // (SSL_free / SSL_CTX_free / SSL_ctrl / SSL_get_error) are missing on some
    // Android 10 Conscrypt builds and used to abort every connection.
    if(!s.SSL_CTX_new||!s.SSL_new||!s.SSL_connect||!s.SSL_write||!s.SSL_read||!s.SSL_set_fd||!s.TLS_client_method){
        if(err) snprintf(err,errLen,"BoringSSL缺符号:%s",s.missing[0]?s.missing:"未知");
        return -1;
    }
    SSL_CTX* ctx=nullptr;
    bool own_ctx=false;
    if(g_shared_ctx){
        ctx=g_shared_ctx;                       // reuse
    } else {
        ctx=s.SSL_CTX_new(s.TLS_client_method());
        own_ctx=true;
    }
    if(!ctx){ if(err) snprintf(err,errLen,"SSL_CTX_new返回NULL"); return -1; }
    if(s.SSL_CTX_set_verify) s.SSL_CTX_set_verify(ctx,0,nullptr);
    // Some Android 10 devices fail the handshake when the client offers TLS1.3.
    // Forcing TLS1.2 max version makes those devices work.
    if(maxVersion==1 && s.SSL_CTX_set_max_proto_version){
        s.SSL_CTX_set_max_proto_version(ctx,0x0303);   // TLS1_2_VERSION
    }
    SSL* ssl=s.SSL_new(ctx);
    if(!ssl){ if(own_ctx&&s.SSL_CTX_free) s.SSL_CTX_free(ctx); if(err) snprintf(err,errLen,"SSL_new返回NULL"); return -1; }
    // SNI: prefer the dedicated exported symbol, fall back to SSL_ctrl.
    if(s.SSL_set_tlsext_host_name) s.SSL_set_tlsext_host_name(ssl,host);
    else if(s.SSL_ctrl) s.SSL_ctrl(ssl,SSL_CTRL_SET_TLSEXT_HOSTNAME,TLSEXT_NAMETYPE_host_name,(void*)host);
    s.SSL_set_fd(ssl,fd);
    if(s.SSL_connect(ssl)!=1){
        if(err) snprintf(err,errLen,"TLS握手失败");
        if(s.SSL_free) s.SSL_free(ssl);
        if(own_ctx&&s.SSL_CTX_free) s.SSL_CTX_free(ctx); return -1;
    }
    std::string req;
    req+=method; req+=" "; req+=path; req+=" HTTP/1.1\r\n";
    req+="Host: "; req+=host; req+="\r\n";
    req+="User-Agent: Mozilla/5.0 (Linux; Android 10)\r\n";
    req+="Accept: */*\r\n";
    if(!strcmp(method,"POST")){
        req+="Content-Type: application/x-www-form-urlencoded\r\n";
        char cl[64]; snprintf(cl,sizeof(cl),"Content-Length: %zu\r\n",body.size());
        req+=cl;
    }
    req+="Connection: close\r\n\r\n";
    req+=body;
    size_t sent=0;
    while(sent<req.size()){
        int w=s.SSL_write(ssl,req.data()+sent,(int)(req.size()-sent));
        if(w<=0){ if(err) snprintf(err,errLen,"SSL写入失败"); if(s.SSL_free) s.SSL_free(ssl); if(own_ctx&&s.SSL_CTX_free) s.SSL_CTX_free(ctx); return -1; }
        sent+=(size_t)w;
    }
    std::string raw; char buf[16384]; int r;
    while((r=s.SSL_read(ssl,buf,sizeof(buf)))>0) raw.append(buf,(size_t)r);
    if(s.SSL_free) s.SSL_free(ssl);
    if(own_ctx){
        if(s.SSL_CTX_free) s.SSL_CTX_free(ctx);
        else g_shared_ctx=ctx;    // cannot free -> keep it for the next request
    }
    size_t he=raw.find("\r\n\r\n");
    if(he==std::string::npos){ if(err) snprintf(err,errLen,"HTTPS响应格式异常"); return -1; }
    int code=atoi(raw.c_str()+raw.find(' ')+1);
    out=raw.substr(he+4);
    // NOTE: do NOT strip the trailing newline. For /api/cmd the body is
    // "<seq>\n<base64>" and the newline is the protocol separator -- removing
    // it made the device side report "格式异常(0)" for every empty command.
    while(!out.empty()&&(out.back()=='\r')) out.pop_back();
    if(code!=200){ if(err) snprintf(err,errLen,"HTTPS %d",code); return -1; }
    if(out.find("<html")!=std::string::npos||out.find("DOCTYPE")!=std::string::npos){
        if(err) snprintf(err,errLen,"返回HTML(被WAF拦截?)"); return -1;
    }
    return 0;
}

// The fallback IP list for the backend host (public IPs, verified reachable).
static const char* NET_FALLBACK_IPS[]={"120.53.70.50","120.53.95.193"};

// Perform a request trying L1 -> L2 -> L3. Fills diag with per-step details.
static bool NetRequest(SSLBind& s, const char* host, const char* path,
                       const char* method, const std::string& body,
                       std::string& out, NetDiag* diag){
    char err[128]="";
    int t0=NowMs();
    // CRITICAL: make sure BoringSSL is loaded before any TLS call. Without this
    // every function pointer is null and all requests fail silently -- which is
    // exactly why the diagnostic thread worked while the real ones did not.
    if(!s.ok && !LoadSSL(s)){
        DiagAdd(*diag,"BoringSSL",s.err[0]?s.err:"libssl.so不可用",0,0);
        snprintf(diag->summary,sizeof(diag->summary),"连接失败：%s",s.err[0]?s.err:"libssl.so不可用");
        diag->total_ms=NowMs()-t0;
        diag->done=true;
        return false;
    }
    // ---- L1: hardcoded public IPs first (instant, no DNS dependency) ----
    bool got=false;
    for(const char* ip: NET_FALLBACK_IPS){
        int t1=NowMs();
        int fd=ConnectIP(ip,443,6000,err,sizeof(err));
        if(fd<0){ char d[120]; snprintf(d,sizeof(d),"%s",err); DiagAdd(*diag,"直连IP",d,0,NowMs()-t1); continue; }
        DiagAdd(*diag,"直连IP",ip,1,NowMs()-t1);
        int t2=NowMs();
        std::string r;
        if(HttpsOverFd(s,fd,host,path,method,body,r,err,sizeof(err),0)==0){
            DiagAdd(*diag,"TLS+HTTP","成功(直连IP)",1,NowMs()-t2);
            close(fd); out=r; diag->success=true; diag->total_ms=NowMs()-t0; return true;
        }
        char d[120]; snprintf(d,sizeof(d),"%s",err); DiagAdd(*diag,"TLS+HTTP",d,0,NowMs()-t2);
        close(fd);
    }
    // ---- L2: DNS resolution (capped at 4s) then HTTPS by hostname ----
    {
        char ips[4][40]; int timedOut=0;
        int dt=NowMs()-t0;
        int nip=ResolveHost(host,ips,4,&timedOut);
        if(nip>0){
            char d[120]; snprintf(d,sizeof(d),"%d个地址 %s",nip,ips[0]); DiagAdd(*diag,"DNS解析",d,1,NowMs()-t0-dt);
            for(int i=0;i<nip && i<2;i++){
                int t1=NowMs();
                int fd=ConnectIP(ips[i],443,6000,err,sizeof(err));
                if(fd<0){ char d[120]; snprintf(d,sizeof(d),"%s",err); DiagAdd(*diag,"TCP连接",d,0,NowMs()-t1); continue; }
                DiagAdd(*diag,"TCP连接",ips[i],1,NowMs()-t1);
                int t2=NowMs();
                std::string r;
                if(HttpsOverFd(s,fd,host,path,method,body,r,err,sizeof(err),0)==0){
                    DiagAdd(*diag,"TLS+HTTP","成功",1,NowMs()-t2);
                    close(fd); out=r; diag->success=true; diag->total_ms=NowMs()-t0; return true;
                }
                char d[120]; snprintf(d,sizeof(d),"%s",err); DiagAdd(*diag,"TLS+HTTP",d,0,NowMs()-t2);
                close(fd);
            }
        } else if(timedOut){
            DiagAdd(*diag,"DNS解析","超时(>4s)，已跳过",2,4000);
        } else {
            DiagAdd(*diag,"DNS解析","解析失败",0,NowMs()-t0-dt);
        }
    }
    // ---- L3: hardcoded IP + TLS1.2 forced (old devices fail TLS1.3) ----
    if(s.ok){
        for(const char* ip: NET_FALLBACK_IPS){
            int t1=NowMs();
            int fd=ConnectIP(ip,443,6000,err,sizeof(err));
            if(fd<0) continue;
            int t2=NowMs();
            std::string r;
            if(HttpsOverFd(s,fd,host,path,method,body,r,err,sizeof(err),1)==0){
                DiagAdd(*diag,"TLS1.2降级","成功(强制TLS1.2)",1,NowMs()-t2);
                close(fd); out=r; diag->success=true; diag->total_ms=NowMs()-t0; return true;
            }
            char d[120]; snprintf(d,sizeof(d),"%s",err); DiagAdd(*diag,"TLS1.2降级",d,0,NowMs()-t2);
            close(fd);
        }
    }
    // ---- probe: report which symbols are missing (diagnostic value) ----
    if(!s.ok){
        DiagAdd(*diag,"BoringSSL",s.err[0]?s.err:"libssl.so不可用",0,0);
    } else {
        char d[120];
        snprintf(d,sizeof(d),"核心符号齐全");
        if(!s.SSL_set_tlsext_host_name) snprintf(d,sizeof(d),"缺SNI专用符号(用SSL_ctrl替代)");
        DiagAdd(*diag,"BoringSSL",d,1,0);
    }
    // ---- probe: plain HTTP (diagnostic only; this server forces HTTPS) ----
    {
        int fd=ConnectIP(NET_FALLBACK_IPS[0],80,3000,err,sizeof(err));
        if(fd>=0){
            std::string r; char e2[128]="";
            if(HttpPlain(fd,host,path,method,body,r,e2,sizeof(e2))==0)
                DiagAdd(*diag,"HTTP明文","端口80可用(非降级路径)",1,0);
            else
                DiagAdd(*diag,"HTTP明文","端口80强制跳转HTTPS",2,0);
            close(fd);
        }
    }
    snprintf(diag->summary,sizeof(diag->summary),"连接失败：直连IP/DNS/TLS1.2 三种方式均未成功");
    diag->total_ms=NowMs()-t0;
    diag->done=true;
    return false;
}

static bool HttpsGet(SSLBind& s,const char* host,const char* path,std::string& out,char* err,size_t errlen){
    NetDiag d; DiagReset(d);
    bool ok=NetRequest(s,host,path,"GET",std::string(),out,&d);
    if(!ok && err) snprintf(err,errlen,"%s",d.summary[0]?d.summary:"请求失败");
    return ok;
}
static bool HttpsPost(SSLBind& s,const char* host,const char* path,const std::string& body,
                      std::string& out,char* err,size_t errlen){
    NetDiag d; DiagReset(d);
    bool ok=NetRequest(s,host,path,"POST",body,out,&d);
    if(!ok && err) snprintf(err,errlen,"%s",d.summary[0]?d.summary:"请求失败");
    return ok;
}

// Pure diagnostic run (no side effects), fills NetDiag for the menu.
static void RunDiag(SSLBind& s,const char* host,const char* path,NetDiag& diag){
    DiagReset(diag);
    diag.running=true;
    // Load SSL first so the symbol report is visible even if everything fails.
    LoadSSL(s);
    std::string out;
    NetRequest(s,host,path,"GET",std::string(),out,&diag);
    diag.running=false;
    diag.done=true;
    if(diag.success) snprintf(diag.summary,sizeof(diag.summary),"连接正常，总耗时 %dms",diag.total_ms);
    else snprintf(diag.summary,sizeof(diag.summary),"连接失败：已尝试 直连IP/DNS/TLS1.2");
}

#endif
