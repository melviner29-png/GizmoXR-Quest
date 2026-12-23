#pragma once
#include "gizmoxr_frames.h"
#include "gizmoxr_pose_history.h"
#include "gizmoxr_eye.h"
#include <android/log.h>
#include <chrono>
#include <cmath>
namespace GizmoScreen {
inline GLuint Shader(GLenum type,const char* src){GLuint s=glCreateShader(type);glShaderSource(s,1,&src,nullptr);glCompileShader(s);GLint ok=0;glGetShaderiv(s,GL_COMPILE_STATUS,&ok);if(!ok){char log[1024]{};glGetShaderInfoLog(s,sizeof(log),nullptr,log);__android_log_print(ANDROID_LOG_ERROR,"GizmoXRScreen","Shader: %s",log);glDeleteShader(s);return 0;}return s;}
inline GLuint Program(const char* vs,const char* fs){GLuint v=Shader(GL_VERTEX_SHADER,vs),f=Shader(GL_FRAGMENT_SHADER,fs);if(!v || !f){glDeleteShader(v);glDeleteShader(f);return 0;}GLuint p=glCreateProgram();glAttachShader(p,v);glAttachShader(p,f);glLinkProgram(p);glDeleteShader(v);glDeleteShader(f);GLint ok=0;glGetProgramiv(p,GL_LINK_STATUS,&ok);if(!ok){glDeleteProgram(p);return 0;}return p;}
// Stored and current orientations are both left-eye OpenXR poses.
// Map a current eye ray back into the source image's camera coordinates.
inline bool GX57Delta(XrQuaternionf a,XrQuaternionf b,int64_t ageUs,XrQuaternionf& out) {
    if(ageUs<0 || ageUs>=350000) return false;
    XrQuaternionf d{
        a.w*b.x-a.x*b.w-a.y*b.z+a.z*b.y,
        a.w*b.y+a.x*b.z-a.y*b.w-a.z*b.x,
        a.w*b.z-a.x*b.y+a.y*b.x-a.z*b.w,
        a.w*b.w+a.x*b.x+a.y*b.y+a.z*b.z
    };
    const float n=std::sqrt(d.x*d.x+d.y*d.y+d.z*d.z+d.w*d.w);
    if(!(n>0.95f && n<1.05f)) return false;
    const float k=(d.w<0?-1.f:1.f)/n;
    d.x*=k; d.y*=k; d.z*=k; d.w*=k;
    const float v=std::sqrt(d.x*d.x+d.y*d.y+d.z*d.z);
    if(v<1e-6f) return false;
    // Limit exposed borders to a 12 degree correction. Fade stale samples.
    float halfAngle=std::atan2(v,d.w);
    if(halfAngle>0.104719755f) halfAngle=0.104719755f;
    if(ageUs>250000) halfAngle*=float(350000-ageUs)/100000.f;
    const float scale=std::sin(halfAngle)/v;
    out={d.x*scale,d.y*scale,d.z*scale,std::cos(halfAngle)};
    return true;
}

inline unsigned long long gx79Generation=0; inline void GX79NewContext(){++gx79Generation;}
inline bool Draw(const XrMatrix4x4f& vp,const XrPosef& pose,const XrFovf& displayFov,bool& rendererReady){
    static uint64_t textureId=0;
    static XrQuaternionf correction{0,0,0,1};
    static bool applyRotation=false;
using Clock=std::chrono::steady_clock; static bool init=false,ready=false,placed=false,valid=false,frameMono=false;static GLuint warp=0;static GLuint cp=0,sp=0,ip=0,vao=0,tex=0,fbo=0;static float cx=0,cy=0,cz=0,rx=1,rz=0;static unsigned frames=0;static Clock::time_point last{};
static auto getBuffer=reinterpret_cast<EGLClientBuffer (*)(const AHardwareBuffer*)>(eglGetProcAddress("eglGetNativeClientBufferANDROID"));static auto makeImage=reinterpret_cast<PFNEGLCREATEIMAGEKHRPROC>(eglGetProcAddress("eglCreateImageKHR"));static auto freeImage=reinterpret_cast<PFNEGLDESTROYIMAGEKHRPROC>(eglGetProcAddress("eglDestroyImageKHR"));static auto bindImage=reinterpret_cast<PFNGLEGLIMAGETARGETTEXTURE2DOESPROC>(eglGetProcAddress("glEGLImageTargetTexture2DOES"));
static unsigned long long gx79Seen=0; if(gx79Seen!=gx79Generation){gx79Seen=gx79Generation; init=ready=placed=valid=frameMono=false; warp=cp=sp=ip=vao=tex=fbo=0; textureId=0; correction=XrQuaternionf{0,0,0,1}; applyRotation=false; frames=0; last=Clock::time_point{}; __android_log_print(ANDROID_LOG_INFO,"GizmoXRScreen","GX79 graphics context reset generation=%llu",gx79Generation);}
if(!init){init=true;if(!getBuffer || !makeImage || !freeImage || !bindImage){__android_log_print(ANDROID_LOG_ERROR,"GizmoXRScreen","Missing EGL functions");return false;}
cp=Program("#version 300 es\nout vec2 uv;void main(){uv=vec2(float(gl_VertexID&1),float(gl_VertexID>>1));gl_Position=vec4(uv*2.0-1.0,0,1);}","#version 300 es\n#extension GL_OES_EGL_image_external_essl3 : require\nprecision highp float;in vec2 uv;uniform highp samplerExternalOES video;uniform vec4 crop;out vec4 color;vec3 gxSample(vec2 p,float b){p=clamp(p,vec2(b,0.0),vec2(b+959.0,1079.0));return texture(video,crop.xy+p*crop.zw/vec2(1919.0,1079.0)).rgb;}void main(){vec2 p=gl_FragCoord.xy-vec2(0.5);float b=step(960.0,p.x)*960.0;vec3 c=gxSample(p,b);vec3 n=gxSample(p+vec2(0,1),b);vec3 s=gxSample(p-vec2(0,1),b);vec3 e=gxSample(p+vec2(1,0),b);vec3 w=gxSample(p-vec2(1,0),b);c+=clamp((c-(n+s+e+w)*0.25)*0.35,vec3(-0.045),vec3(0.045));float l=dot(c,vec3(0.2126,0.7152,0.0722));c=mix(vec3(l),c,1.35);c=(c-0.5)*1.08+0.5;color=vec4(clamp(c,0.0,1.0),1.0);}");
sp=Program("#version 300 es\nuniform mat4 vp;uniform vec3 center;uniform vec3 right;out vec2 uv;void main(){uv=vec2(float(gl_VertexID&1),float(gl_VertexID>>1));vec3 p=center+right*((uv.x-0.5)*1.6)+vec3(0,(uv.y-0.5)*0.9,0);gl_Position=vp*vec4(p,1);}","#version 300 es\nprecision mediump float;in vec2 uv;uniform sampler2D video;out vec4 color;void main(){color=vec4(texture(video,vec2(clamp(uv.x*0.5,0.5/1920.0,959.5/1920.0),uv.y)).rgb,1);}");
ip=Program("#version 300 es\nout vec2 uv;void main(){uv=vec2(float(gl_VertexID&1),float(gl_VertexID>>1));gl_Position=vec4(uv*2.0-1.0,0,1);}","#version 300 es\nprecision highp float;in vec2 uv;uniform sampler2D video;uniform float eye;out vec4 color;void main(){float hx=clamp(uv.x*0.5,0.5/1920.0,959.5/1920.0);float x=eye*0.5+hx;color=vec4(texture(video,vec2(x,uv.y)).rgb,1);}");
// Keep the original immersive program available if the new shader fails.
warp=Program(R"GX(#version 300 es
uniform vec4 deltaQ;
uniform vec4 displayBounds;
out highp vec3 sourceRay;
void main(){
    vec2 uv=vec2(float(gl_VertexID&1),float(gl_VertexID>>1));
    vec3 r=vec3(mix(displayBounds.xy,displayBounds.zw,uv),-1.0);
    vec3 t=2.0*cross(deltaQ.xyz,r);
    sourceRay=r+deltaQ.w*t+cross(deltaQ.xyz,t);
    gl_Position=vec4(uv*2.0-1.0,0.0,1.0);
}
)GX",R"GX(#version 300 es
precision highp float;
in highp vec3 sourceRay;
uniform sampler2D video;
uniform vec4 sourceBounds;
uniform float eye;
out vec4 color;
void main(){
    vec2 slope=sourceRay.xy/max(-sourceRay.z,0.0001);
    vec2 uv=(slope-sourceBounds.xy)/(sourceBounds.zw-sourceBounds.xy);
    vec2 edge=min(uv,1.0-uv);
    float fade=smoothstep(0.0,0.012,min(edge.x,edge.y))*step(0.0001,-sourceRay.z);
    vec2 halfTexel=0.5/vec2(960.0,1080.0);
    uv=clamp(uv,halfTexel,1.0-halfTexel);
    color=vec4(texture(video,vec2((eye+uv.x)*0.5,uv.y)).rgb*fade,1.0);
}
)GX");
__android_log_print(ANDROID_LOG_INFO,"GX57","Warp shader ready=%d",int(warp!=0));
if(!cp || !sp || !ip){__android_log_print(ANDROID_LOG_ERROR,"GizmoXRScreen","Shader setup failed");return false;}glGenVertexArrays(1,&vao);glGenTextures(1,&tex);glBindTexture(GL_TEXTURE_2D,tex);glTexStorage2D(GL_TEXTURE_2D,1,GL_RGBA8,1920,1080);glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_MIN_FILTER,GL_LINEAR);glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_MAG_FILTER,GL_LINEAR);glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_WRAP_S,GL_CLAMP_TO_EDGE);glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_WRAP_T,GL_CLAMP_TO_EDGE);glGenFramebuffers(1,&fbo);ready=true;__android_log_print(ANDROID_LOG_INFO,"GizmoXRScreen","GPU renderer ready");}
rendererReady=ready;
if(!ready)return false; GLint oldFbo=0,viewport[4];glGetIntegerv(GL_FRAMEBUFFER_BINDING,&oldFbo);glGetIntegerv(GL_VIEWPORT,viewport);glBindVertexArray(vao);glActiveTexture(GL_TEXTURE0);
if(GizmoXREyeIndex()==0){
    static GX42::Metric gx84Lock, gx84Acquire, gx84Finish, gx84Total;
    const auto gx84Start = GX42::nowUs();
    int64_t gx84Locked=0, gx84Acquired=0, gx84FinishUs=0, gx84Released=0;
    bool gx84Copied=false;
    {
    std::lock_guard<std::mutex> lock(GizmoVideo::readerMutex);
    gx84Locked=GX42::nowUs();
    AImage* image=nullptr;
    if(GizmoVideo::activeReader && AImageReader_acquireLatestImage(GizmoVideo::activeReader,&image)==AMEDIA_OK && image){
    gx84Acquired=GX42::nowUs();
AHardwareBuffer* buffer=nullptr;AImageCropRect crop{};if(AImage_getHardwareBuffer(image,&buffer)==AMEDIA_OK && buffer && AImage_getCropRect(image,&crop)==AMEDIA_OK){AHardwareBuffer_Desc desc{};AHardwareBuffer_describe(buffer,&desc); static unsigned gx61Count=0; if(gx61Count++%300==0)__android_log_print(ANDROID_LOG_INFO,"GX61","BUFFER=%ux%u CROP=%d,%d,%d,%d VISIBLE=%dx%d",desc.width,desc.height,crop.left,crop.top,crop.right,crop.bottom,crop.right-crop.left,crop.bottom-crop.top);auto display=eglGetCurrentDisplay();EGLint attrs[]={EGL_IMAGE_PRESERVED_KHR,EGL_TRUE,EGL_NONE};auto ei=makeImage(display,EGL_NO_CONTEXT,0x3140,getBuffer(buffer),attrs);
if(ei!=EGL_NO_IMAGE_KHR && desc.width>=1920 && desc.height>=1080){GLuint ext=0;glGenTextures(1,&ext);glBindTexture(GL_TEXTURE_EXTERNAL_OES,ext);glTexParameteri(GL_TEXTURE_EXTERNAL_OES,GL_TEXTURE_MIN_FILTER,GL_LINEAR);glTexParameteri(GL_TEXTURE_EXTERNAL_OES,GL_TEXTURE_MAG_FILTER,GL_LINEAR);glTexParameteri(GL_TEXTURE_EXTERNAL_OES,GL_TEXTURE_WRAP_S,GL_CLAMP_TO_EDGE);glTexParameteri(GL_TEXTURE_EXTERNAL_OES,GL_TEXTURE_WRAP_T,GL_CLAMP_TO_EDGE);bindImage(GL_TEXTURE_EXTERNAL_OES,ei);glBindFramebuffer(GL_FRAMEBUFFER,fbo);glFramebufferTexture2D(GL_FRAMEBUFFER,GL_COLOR_ATTACHMENT0,GL_TEXTURE_2D,tex,0);if(glCheckFramebufferStatus(GL_FRAMEBUFFER)==GL_FRAMEBUFFER_COMPLETE){glViewport(0,0,1920,1080);glDisable(GL_DEPTH_TEST);glDisable(GL_CULL_FACE);textureId=0;glUseProgram(cp);glUniform1i(glGetUniformLocation(cp,"video"),0);glUniform4f(glGetUniformLocation(cp,"crop"),(crop.left+0.5f)/desc.width,(crop.bottom-0.5f)/desc.height,1919.0f/desc.width,-1079.0f/desc.height);glDrawArrays(GL_TRIANGLE_STRIP,0,4);
    const auto gx84BeforeFinish=GX42::nowUs();
    glFinish();
    gx84FinishUs=GX42::nowUs()-gx84BeforeFinish;
    if(glGetError()==GL_NO_ERROR){
    gx84Copied=true;
    static unsigned gx55Matched=0,gx55Missing=0; uint64_t gx55Id=0; int64_t ts=0; if(AImage_getTimestamp(image,&ts)==AMEDIA_OK){auto poseIt=GizmoVideo::frameTrackingIds.find(ts); if(poseIt!=GizmoVideo::frameTrackingIds.end())gx55Id=poseIt->second;auto it=GizmoVideo::frameModes.find(ts); if(it!=GizmoVideo::frameModes.end()){if(frameMono!=it->second){frameMono=it->second;placed=false;__android_log_print(ANDROID_LOG_INFO,"GizmoXRScreen","MODE %s",frameMono?"2D MENU":"3D IMMERSIVE");}}} textureId=frameMono?0:gx55Id; if(gx55Id)++gx55Matched;else ++gx55Missing; if(gx55Id && !frameMono){static unsigned hits=0,misses=0; static double ageSum=0,angleSum=0,maxAngle=0,maxAge=0; GX56::PoseEntry original{}; if(GX56::Lookup(gx55Id,original)){const auto& a=original.orientation; const auto& b=pose.orientation; double dot=std::fabs(double(a.x)*b.x+double(a.y)*b.y+double(a.z)*b.z+double(a.w)*b.w); if(dot>1.0)dot=1.0; double angle=2.0*std::acos(dot)*57.295779513; double age=(GX42::nowUs()-original.timeUs)/1000.0; ageSum+=age; angleSum+=angle; if(angle>maxAngle)maxAngle=angle; if(age>maxAge)maxAge=age; ++hits;}else ++misses; if(hits+misses>=120){__android_log_print(ANDROID_LOG_INFO,"GX56","GX56 HISTORY hits=%u misses=%u avgAgeMs=%.2f maxAgeMs=%.2f avgAngleDeg=%.2f maxAngleDeg=%.2f",hits,misses,hits?ageSum/hits:0.0,maxAge,hits?angleSum/hits:0.0,maxAngle); hits=misses=0; ageSum=angleSum=maxAngle=maxAge=0;}} if((gx55Matched+gx55Missing)%300==0)__android_log_print(ANDROID_LOG_INFO,"GizmoXRScreen","GX55 TRACKING matched=%u missing=%u id=%llu",gx55Matched,gx55Missing,static_cast<unsigned long long>(gx55Id)); valid=true;last=Clock::now();if(++frames==1 || frames%300==0)__android_log_print(ANDROID_LOG_INFO,"GizmoXRScreen","GPU frames: %u",frames);}}glDeleteTextures(1,&ext);}else if(frames==0)__android_log_print(ANDROID_LOG_ERROR,"GizmoXRScreen","Buffer import failed");if(ei!=EGL_NO_IMAGE_KHR)freeImage(display,ei);}
    AImage_delete(image);
    }
    }
    gx84Released=GX42::nowUs();
    if(gx84Copied){
        gx84Lock.record("GX84_render_lock",gx84Locked-gx84Start);
        gx84Acquire.record("GX84_acquire",gx84Acquired-gx84Locked);
        gx84Finish.record("GX84_finish",gx84FinishUs);
        gx84Total.record("GX84_image_total",gx84Released-gx84Start);
    }
}
glBindFramebuffer(GL_FRAMEBUFFER,oldFbo);glViewport(viewport[0],viewport[1],viewport[2],viewport[3]);glEnable(GL_DEPTH_TEST);
// Decide on the left eye so a timeout cannot split a stereo pair.
static bool show=false, wasShowing=false;
if(GizmoXREyeIndex()==0){
    show=valid && Clock::now()-last<std::chrono::seconds(1);
    if(!show)placed=false;
}
if(GizmoXREyeIndex()==0 && show) {
    static GX42::Metric reuseAge, imageInterval;
    static unsigned shown=0, repeated=0, prior=0;
    if(prior==frames) ++repeated;
    else imageInterval.tick("image_interval",GX42::nowUs());
    prior=frames;
    reuseAge.record("texture_age",std::chrono::duration_cast<std::chrono::microseconds>(Clock::now()-last).count());
    if(++shown==300) {
        __android_log_print(ANDROID_LOG_INFO,"GX42","shown=300 repeated=%u",repeated);
        shown=repeated=0;
    }
}
 if(GizmoXREyeIndex()==0 && show!=wasShowing){__android_log_print(ANDROID_LOG_INFO,"GizmoXRScreen","DISPLAY %s frame=%u age_ms=%lld",show?"RESTORED":"STALE",frames,(long long)std::chrono::duration_cast<std::chrono::milliseconds>(Clock::now()-last).count());wasShowing=show;}static Clock::time_point previewStart{}; static bool immersivePreview=false; if(GizmoXREyeIndex()==0){if(show && previewStart==Clock::time_point{})previewStart=Clock::now(); auto elapsed=Clock::now()-previewStart; immersivePreview=!frameMono;}if(show && immersivePreview){
    const unsigned eye=GizmoXREyeIndex();
    if(eye==0){
        // Resolve again on repeated video frames and after tracking recalibration.
        GX56::PoseEntry source{};
        const bool found64=warp && textureId && GX56::Lookup(textureId,source);
        const int64_t age64=found64 ? GX42::nowUs()-source.timeUs : -1;
        applyRotation=found64 && GX57Delta(source.orientation,pose.orientation,age64,correction);
        // GX64: one sample per immersive left-eye draw, including repeated video.
        static unsigned total64=0,miss64=0,stale64=0,valid64=0,over64=0,bad64=0;
        static double sumMs64=0,maxMs64=0,sumDeg64=0,maxDeg64=0;
        if(!found64) ++miss64;
        else if(age64<0 || age64>=350000) ++stale64;
        else {
            const auto& a64=source.orientation;
            const auto& b64=pose.orientation;
            auto dot64=[](const XrQuaternionf& a,const XrQuaternionf& b)->double{
                return double(a.x)*b.x+double(a.y)*b.y+double(a.z)*b.z+double(a.w)*b.w;
            };
            const double norm64=std::sqrt(dot64(a64,a64)*dot64(b64,b64));
            if(norm64>0.95 && norm64<1.05){
                const double c64=std::abs(dot64(a64,b64))/norm64;
                const double deg64=114.591559026*std::acos(c64>1.0?1.0:c64);
                const double ms64=age64/1000.0;
                ++valid64;
                if(deg64>12.0) ++over64;
                sumDeg64+=deg64;
                sumMs64+=ms64;
                if(deg64>maxDeg64) maxDeg64=deg64;
                if(ms64>maxMs64) maxMs64=ms64;
            } else ++bad64;
        }
        if(++total64==300){
            const double n64=valid64?valid64:1;
            __android_log_print(ANDROID_LOG_INFO,"GX64",
                "draws=300 valid=%u unavailable=%u stale=%u bad=%u ageMsAvg=%.2f ageMsMax=%.2f angleAvg=%.3f angleMax=%.3f over12=%u",
                valid64,miss64,stale64,bad64,sumMs64/n64,maxMs64,sumDeg64/n64,maxDeg64,over64);
            total64=miss64=stale64=valid64=over64=bad64=0;
            sumMs64=maxMs64=sumDeg64=maxDeg64=0;
        }
        static unsigned draws=0,corrected=0;
        if(applyRotation) ++corrected;
        if(++draws==300){
            __android_log_print(ANDROID_LOG_INFO,"GX57","Immersive draws=300 corrected=%u unchanged=%u",corrected,300-corrected);
            draws=corrected=0;
        }
    }
    const GLuint prog=warp?warp:ip;
    glDisable(GL_DEPTH_TEST);
    glDisable(GL_CULL_FACE);
    glUseProgram(prog);
    glBindTexture(GL_TEXTURE_2D,tex);
    glUniform1i(glGetUniformLocation(prog,"video"),0);
    glUniform1f(glGetUniformLocation(prog,"eye"),float(eye));
    if(warp){
        const XrQuaternionf q=applyRotation?correction:XrQuaternionf{0.f,0.f,0.f,1.f};
        glUniform4f(glGetUniformLocation(prog,"deltaQ"),q.x,q.y,q.z,q.w);
        glUniform4f(glGetUniformLocation(prog,"displayBounds"),
            std::tan(displayFov.angleLeft),std::tan(displayFov.angleDown),
            std::tan(displayFov.angleRight),std::tan(displayFov.angleUp));
        // Xbox GX52 reconstructed eye projections, in tangent space.
        const float side=eye==0?-1.f:1.f;
        glUniform4f(glGetUniformLocation(prog,"sourceBounds"),
            (-1.f+side*0.24732657f)/0.77941615f,std::tan(-0.9599f),
            (1.f+side*0.24732657f)/0.77941615f,std::tan(0.7679f));
    }
    glDrawArrays(GL_TRIANGLE_STRIP,0,4);
    glEnable(GL_DEPTH_TEST);
    glEnable(GL_CULL_FACE);
    glBindVertexArray(0);
    glUseProgram(0);
    return true;
}
if(show){if(!placed){const auto& q=pose.orientation;float fx=-2*(q.x*q.z+q.w*q.y),fz=-(1-2*(q.x*q.x+q.y*q.y));float n=std::sqrt(fx*fx+fz*fz);if(n<0.01f){fx=0;fz=-1;n=1;}fx/=n;fz/=n;cx=pose.position.x+2*fx;cy=pose.position.y;cz=pose.position.z+2*fz;rx=-fz;rz=fx;placed=true;}glDisable(GL_CULL_FACE);glUseProgram(sp);glUniformMatrix4fv(glGetUniformLocation(sp,"vp"),1,GL_FALSE,reinterpret_cast<const GLfloat*>(&vp));glUniform3f(glGetUniformLocation(sp,"center"),cx,cy,cz);glUniform3f(glGetUniformLocation(sp,"right"),rx,0,rz);glBindTexture(GL_TEXTURE_2D,tex);glUniform1i(glGetUniformLocation(sp,"video"),0);glDrawArrays(GL_TRIANGLE_STRIP,0,4);}
glEnable(GL_CULL_FACE);glBindVertexArray(0);glUseProgram(0);return show;
}
}