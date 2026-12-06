// Audio symbol shim: removes the ELF's hard DT_NEEDED on libmediandk.so and
// libaaudio.so. Every AMedia*/AAudio* symbol is defined here and forwards to
// the real library via dlopen/dlsym at first use. If the device lacks these
// libraries (stripped vphonegaga image), playback degrades gracefully instead
// of the dynamic linker killing the process before main() ever runs.
#include <dlfcn.h>
#include <stddef.h>
#include <stdint.h>
#include <sys/types.h>

extern "C" {

typedef struct AMediaExtractor AMediaExtractor;
typedef struct AMediaFormat AMediaFormat;
typedef struct AMediaCodec AMediaCodec;
typedef struct AMediaCodecBufferInfo AMediaCodecBufferInfo;
typedef struct AMediaCrypto AMediaCrypto;
typedef struct ANativeWindow ANativeWindow;
typedef struct AAudioStream AAudioStream;
typedef struct AAudioStreamBuilder AAudioStreamBuilder;
typedef int media_status_t;
typedef int aaudio_result_t;
typedef int aaudio_format_t;
typedef int aaudio_performance_mode_t;
typedef int32_t aaudio_data_callback_result_t;
typedef void (*AAudioStream_dataCallback)(AAudioStream*, void*, void*, int32_t);
typedef void (*AAudioStream_errorCallback)(AAudioStream*, void*, aaudio_result_t);

static void* h_media=nullptr;
static void* h_aaudio=nullptr;
static void* h_native=nullptr;
static bool tried_media=false, tried_aaudio=false, tried_native=false;
static void* media(){ if(!tried_media){ tried_media=true; h_media=dlopen("libmediandk.so",RTLD_NOW|RTLD_LOCAL);} return h_media; }
static void* aaudio(){ if(!tried_aaudio){ tried_aaudio=true; h_aaudio=dlopen("libaaudio.so",RTLD_NOW|RTLD_LOCAL);} return h_aaudio; }
// ANativeWindow_lock/unlockAndPost live in libnativewindow.so (core graphics,
// always present, no ICU dependency). Fall back to libandroid.so only if the
// stripped device lacks libnativewindow.so. This removes the DT_NEEDED on
// libandroid.so, which was dragging in the missing libandroidicu.so.
static void* nativewin(){
    if(!tried_native){
        tried_native=true;
        h_native=dlopen("libnativewindow.so",RTLD_NOW|RTLD_LOCAL);
        if(!h_native) h_native=dlopen("libandroid.so",RTLD_NOW|RTLD_LOCAL);
    }
    return h_native;
}

// Stable AOSP key values (declared extern const char* in NDK header).
const char* AMEDIAFORMAT_KEY_MIME="mime";
const char* AMEDIAFORMAT_KEY_SAMPLE_RATE="sample-rate";
const char* AMEDIAFORMAT_KEY_CHANNEL_COUNT="channel-count";

// ---- MediaExtractor ----
#define RESOLVE(libvar,libfn,fnptr,name,type) \
    if(!fnptr) fnptr=(type)dlsym(libfn(),name); \
    if(!fnptr) return

AMediaExtractor* AMediaExtractor_new(void){
    typedef AMediaExtractor*(*F)(void); static F f=nullptr;
    RESOLVE(h_media,media,f,"AMediaExtractor_new",F) nullptr; return f();
}
media_status_t AMediaExtractor_delete(AMediaExtractor* a){
    typedef media_status_t(*F)(AMediaExtractor*); static F f=nullptr;
    RESOLVE(h_media,media,f,"AMediaExtractor_delete",F) (media_status_t)0; return f(a);
}
media_status_t AMediaExtractor_setDataSource(AMediaExtractor* a,const char* loc){
    typedef media_status_t(*F)(AMediaExtractor*,const char*); static F f=nullptr;
    RESOLVE(h_media,media,f,"AMediaExtractor_setDataSource",F) (media_status_t)-1; return f(a,loc);
}
size_t AMediaExtractor_getTrackCount(AMediaExtractor* a){
    typedef size_t(*F)(AMediaExtractor*); static F f=nullptr;
    RESOLVE(h_media,media,f,"AMediaExtractor_getTrackCount",F) (size_t)0; return f(a);
}
AMediaFormat* AMediaExtractor_getTrackFormat(AMediaExtractor* a,size_t idx){
    typedef AMediaFormat*(*F)(AMediaExtractor*,size_t); static F f=nullptr;
    RESOLVE(h_media,media,f,"AMediaExtractor_getTrackFormat",F) nullptr; return f(a,idx);
}
media_status_t AMediaExtractor_selectTrack(AMediaExtractor* a,size_t idx){
    typedef media_status_t(*F)(AMediaExtractor*,size_t); static F f=nullptr;
    RESOLVE(h_media,media,f,"AMediaExtractor_selectTrack",F) (media_status_t)0; return f(a,idx);
}
ssize_t AMediaExtractor_readSampleData(AMediaExtractor* a,uint8_t* buf,size_t cap){
    typedef ssize_t(*F)(AMediaExtractor*,uint8_t*,size_t); static F f=nullptr;
    RESOLVE(h_media,media,f,"AMediaExtractor_readSampleData",F) (ssize_t)-1; return f(a,buf,cap);
}
bool AMediaExtractor_advance(AMediaExtractor* a){
    typedef bool(*F)(AMediaExtractor*); static F f=nullptr;
    RESOLVE(h_media,media,f,"AMediaExtractor_advance",F) false; return f(a);
}

// ---- MediaFormat ----
media_status_t AMediaFormat_delete(AMediaFormat* a){
    typedef media_status_t(*F)(AMediaFormat*); static F f=nullptr;
    RESOLVE(h_media,media,f,"AMediaFormat_delete",F) (media_status_t)0; return f(a);
}
bool AMediaFormat_getString(AMediaFormat* a,const char* name,const char** out){
    typedef bool(*F)(AMediaFormat*,const char*,const char**); static F f=nullptr;
    RESOLVE(h_media,media,f,"AMediaFormat_getString",F) false; return f(a,name,out);
}
bool AMediaFormat_getInt32(AMediaFormat* a,const char* name,int32_t* out){
    typedef bool(*F)(AMediaFormat*,const char*,int32_t*); static F f=nullptr;
    RESOLVE(h_media,media,f,"AMediaFormat_getInt32",F) false; return f(a,name,out);
}

// ---- MediaCodec ----
AMediaCodec* AMediaCodec_createDecoderByType(const char* mime){
    typedef AMediaCodec*(*F)(const char*); static F f=nullptr;
    RESOLVE(h_media,media,f,"AMediaCodec_createDecoderByType",F) nullptr; return f(mime);
}
media_status_t AMediaCodec_delete(AMediaCodec* a){
    typedef media_status_t(*F)(AMediaCodec*); static F f=nullptr;
    RESOLVE(h_media,media,f,"AMediaCodec_delete",F) (media_status_t)0; return f(a);
}
media_status_t AMediaCodec_configure(AMediaCodec* a,const AMediaFormat* fmt,ANativeWindow* s,AMediaCrypto* c,uint32_t fl){
    typedef media_status_t(*F)(AMediaCodec*,const AMediaFormat*,ANativeWindow*,AMediaCrypto*,uint32_t); static F f=nullptr;
    RESOLVE(h_media,media,f,"AMediaCodec_configure",F) (media_status_t)-1; return f(a,fmt,s,c,fl);
}
media_status_t AMediaCodec_start(AMediaCodec* a){
    typedef media_status_t(*F)(AMediaCodec*); static F f=nullptr;
    RESOLVE(h_media,media,f,"AMediaCodec_start",F) (media_status_t)-1; return f(a);
}
ssize_t AMediaCodec_dequeueInputBuffer(AMediaCodec* a,int64_t t){
    typedef ssize_t(*F)(AMediaCodec*,int64_t); static F f=nullptr;
    RESOLVE(h_media,media,f,"AMediaCodec_dequeueInputBuffer",F) (ssize_t)-1; return f(a,t);
}
uint8_t* AMediaCodec_getInputBuffer(AMediaCodec* a,size_t idx,size_t* cap){
    typedef uint8_t*(*F)(AMediaCodec*,size_t,size_t*); static F f=nullptr;
    RESOLVE(h_media,media,f,"AMediaCodec_getInputBuffer",F) nullptr; return f(a,idx,cap);
}
media_status_t AMediaCodec_queueInputBuffer(AMediaCodec* a,size_t idx,off_t off,size_t sz,uint64_t ts,uint32_t fl){
    typedef media_status_t(*F)(AMediaCodec*,size_t,off_t,size_t,uint64_t,uint32_t); static F f=nullptr;
    RESOLVE(h_media,media,f,"AMediaCodec_queueInputBuffer",F) (media_status_t)-1; return f(a,idx,off,sz,ts,fl);
}
ssize_t AMediaCodec_dequeueOutputBuffer(AMediaCodec* a,AMediaCodecBufferInfo* info,int64_t t){
    typedef ssize_t(*F)(AMediaCodec*,AMediaCodecBufferInfo*,int64_t); static F f=nullptr;
    RESOLVE(h_media,media,f,"AMediaCodec_dequeueOutputBuffer",F) (ssize_t)-1; return f(a,info,t);
}
uint8_t* AMediaCodec_getOutputBuffer(AMediaCodec* a,size_t idx,size_t* cap){
    typedef uint8_t*(*F)(AMediaCodec*,size_t,size_t*); static F f=nullptr;
    RESOLVE(h_media,media,f,"AMediaCodec_getOutputBuffer",F) nullptr; return f(a,idx,cap);
}
media_status_t AMediaCodec_releaseOutputBuffer(AMediaCodec* a,size_t idx,bool render){
    typedef media_status_t(*F)(AMediaCodec*,size_t,bool); static F f=nullptr;
    RESOLVE(h_media,media,f,"AMediaCodec_releaseOutputBuffer",F) (media_status_t)-1; return f(a,idx,render);
}

// ---- AAudio ----
aaudio_result_t AAudio_createStreamBuilder(AAudioStreamBuilder** b){
    typedef aaudio_result_t(*F)(AAudioStreamBuilder**); static F f=nullptr;
    RESOLVE(h_aaudio,aaudio,f,"AAudio_createStreamBuilder",F) (aaudio_result_t)-1; return f(b);
}
void AAudioStreamBuilder_setFormat(AAudioStreamBuilder* b,aaudio_format_t v){
    typedef void(*F)(AAudioStreamBuilder*,aaudio_format_t); static F f=nullptr;
    RESOLVE(h_aaudio,aaudio,f,"AAudioStreamBuilder_setFormat",F) ; return f(b,v);
}
void AAudioStreamBuilder_setSampleRate(AAudioStreamBuilder* b,int32_t v){
    typedef void(*F)(AAudioStreamBuilder*,int32_t); static F f=nullptr;
    RESOLVE(h_aaudio,aaudio,f,"AAudioStreamBuilder_setSampleRate",F) ; return f(b,v);
}
void AAudioStreamBuilder_setChannelCount(AAudioStreamBuilder* b,int32_t v){
    typedef void(*F)(AAudioStreamBuilder*,int32_t); static F f=nullptr;
    RESOLVE(h_aaudio,aaudio,f,"AAudioStreamBuilder_setChannelCount",F) ; return f(b,v);
}
void AAudioStreamBuilder_setPerformanceMode(AAudioStreamBuilder* b,aaudio_performance_mode_t v){
    typedef void(*F)(AAudioStreamBuilder*,aaudio_performance_mode_t); static F f=nullptr;
    RESOLVE(h_aaudio,aaudio,f,"AAudioStreamBuilder_setPerformanceMode",F) ; return f(b,v);
}
void AAudioStreamBuilder_setDataCallback(AAudioStreamBuilder* b,AAudioStream_dataCallback cb,void* u){
    typedef void(*F)(AAudioStreamBuilder*,AAudioStream_dataCallback,void*); static F f=nullptr;
    RESOLVE(h_aaudio,aaudio,f,"AAudioStreamBuilder_setDataCallback",F) ; return f(b,cb,u);
}
void AAudioStreamBuilder_setErrorCallback(AAudioStreamBuilder* b,AAudioStream_errorCallback cb,void* u){
    typedef void(*F)(AAudioStreamBuilder*,AAudioStream_errorCallback,void*); static F f=nullptr;
    RESOLVE(h_aaudio,aaudio,f,"AAudioStreamBuilder_setErrorCallback",F) ; return f(b,cb,u);
}
aaudio_result_t AAudioStreamBuilder_delete(AAudioStreamBuilder* b){
    typedef aaudio_result_t(*F)(AAudioStreamBuilder*); static F f=nullptr;
    RESOLVE(h_aaudio,aaudio,f,"AAudioStreamBuilder_delete",F) (aaudio_result_t)-1; return f(b);
}
aaudio_result_t AAudioStreamBuilder_openStream(AAudioStreamBuilder* b,AAudioStream** s){
    typedef aaudio_result_t(*F)(AAudioStreamBuilder*,AAudioStream**); static F f=nullptr;
    RESOLVE(h_aaudio,aaudio,f,"AAudioStreamBuilder_openStream",F) (aaudio_result_t)-1; return f(b,s);
}
aaudio_result_t AAudioStream_requestStart(AAudioStream* s){
    typedef aaudio_result_t(*F)(AAudioStream*); static F f=nullptr;
    RESOLVE(h_aaudio,aaudio,f,"AAudioStream_requestStart",F) (aaudio_result_t)-1; return f(s);
}
aaudio_result_t AAudioStream_requestStop(AAudioStream* s){
    typedef aaudio_result_t(*F)(AAudioStream*); static F f=nullptr;
    RESOLVE(h_aaudio,aaudio,f,"AAudioStream_requestStop",F) (aaudio_result_t)-1; return f(s);
}
aaudio_result_t AAudioStream_close(AAudioStream* s){
    typedef aaudio_result_t(*F)(AAudioStream*); static F f=nullptr;
    RESOLVE(h_aaudio,aaudio,f,"AAudioStream_close",F) (aaudio_result_t)-1; return f(s);
}

// ---- ANativeWindow (removes libandroid.so -> libandroidicu.so dependency) ----
// Signatures match android/native_window.h; structs are opaque to us.
int32_t ANativeWindow_lock(ANativeWindow* w, void* outBuffer, void* dirtyBounds){
    typedef int32_t(*F)(ANativeWindow*,void*,void*); static F f=nullptr;
    RESOLVE(h_native,nativewin,f,"ANativeWindow_lock",F) (int32_t)-1; return f(w,outBuffer,dirtyBounds);
}
int32_t ANativeWindow_unlockAndPost(ANativeWindow* w){
    typedef int32_t(*F)(ANativeWindow*); static F f=nullptr;
    RESOLVE(h_native,nativewin,f,"ANativeWindow_unlockAndPost",F) (int32_t)-1; return f(w);
}

} // extern "C"
