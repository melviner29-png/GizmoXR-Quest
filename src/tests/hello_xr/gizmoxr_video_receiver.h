#pragma once
#include "gizmoxr_decoder.h"
#include "gizmoxr_status.h"
#include <sys/socket.h>
#include <cerrno>
#include <arpa/inet.h>
#include <unistd.h>
#include <poll.h>
#include <sys/time.h>
#include <thread>
#include <chrono>
#include <cstdint>
#include <vector>
#include <android/log.h>
#include <atomic>
#include <ifaddrs.h>
#include <net/if.h>
#include <fcntl.h>
#include <cstring>
#include <cstdio>
// GX89. The video session owns this worker. No reads or writes on the XR thread.
#include <aaudio/AAudio.h>
namespace GX89 {
inline std::atomic<bool> focused{false};
struct Player {
    std::atomic<bool> quit{false};
    uint32_t host;
    char tag[16];
    std::thread worker;
    AAudioStream* stream=nullptr;
    Player(uint32_t ip,const char* hello):host(ip){
        std::memcpy(tag,hello+5,16);
        try{worker=std::thread(&Player::run,this);}
        catch(...){__android_log_print(ANDROID_LOG_ERROR,"GizmoXRAudio","GX89 thread failed");}
    }
    Player(const Player&)=delete;
    ~Player(){quit=true;if(worker.joinable())worker.join();}
    void reset(){
        if(stream){AAudioStream_requestStop(stream);AAudioStream_close(stream);stream=nullptr;}
    }
    bool start(){
        AAudioStreamBuilder* b=nullptr;
        if(AAudio_createStreamBuilder(&b)!=AAUDIO_OK)return false;
        AAudioStreamBuilder_setDirection(b,AAUDIO_DIRECTION_OUTPUT);
        AAudioStreamBuilder_setFormat(b,AAUDIO_FORMAT_PCM_I16);
        AAudioStreamBuilder_setSampleRate(b,48000);
        AAudioStreamBuilder_setChannelCount(b,2);
        AAudioStreamBuilder_setPerformanceMode(b,AAUDIO_PERFORMANCE_MODE_LOW_LATENCY);
        AAudioStreamBuilder_setSharingMode(b,AAUDIO_SHARING_MODE_SHARED);
        auto result=AAudioStreamBuilder_openStream(b,&stream);
        AAudioStreamBuilder_delete(b);
        if(result!=AAUDIO_OK || !stream){stream=nullptr;return false;}
        AAudioStream_setBufferSizeInFrames(stream,1200);
        if(AAudioStream_requestStart(stream)!=AAUDIO_OK){reset();return false;}
        __android_log_print(ANDROID_LOG_INFO,"GizmoXRAudio","GX89 started 48000 Hz stereo");
        return true;
    }
    bool write(const int16_t* pcm){
        int pos=0;
        while(pos<240 && !quit && focused){
            int n=AAudioStream_write(stream,pcm+2*pos,240-pos,15000000LL);
            if(n<=0)return false;
            pos+=n;
        }
        return pos==240;
    }
    void run(){
        int fd=socket(AF_INET,SOCK_DGRAM,0);
        sockaddr_in local{}; local.sin_family=AF_INET; local.sin_port=htons(9003);
        if(fd<0 || bind(fd,reinterpret_cast<sockaddr*>(&local),sizeof(local))!=0){
            __android_log_print(ANDROID_LOG_ERROR,"GizmoXRAudio","GX89 UDP bind errno=%d",errno);
            if(fd>=0)close(fd);
            return;
        }
        int bytes=16384;
        setsockopt(fd,SOL_SOCKET,SO_RCVBUF,&bytes,sizeof(bytes));
        using namespace std::chrono;
        auto last=steady_clock::now(), retry=last;
        uint32_t expected=0;
        bool synced=false;
        unsigned good=0,missed=0,late=0;
        int16_t pcm[480]{},silence[480]{};
        while(!quit){
            pollfd p{fd,POLLIN,0};
            int ready=poll(&p,1,25);
            auto now=steady_clock::now();
            if(!focused || now-last>milliseconds(250)){reset();synced=false;}
            if(ready<0 && errno!=EINTR)break;
            if(ready<=0)continue;
            char data[985];
            sockaddr_in remote{}; socklen_t size=sizeof(remote);
            auto n=recvfrom(fd,data,sizeof(data),MSG_DONTWAIT,reinterpret_cast<sockaddr*>(&remote),&size);
            if(n!=984 || remote.sin_addr.s_addr!=host || std::memcmp(data,"GX89",4) ||
               std::memcmp(data+4,tag,16) || !focused || now<retry)continue;
            if(!stream && !start()){
                __android_log_print(ANDROID_LOG_ERROR,"GizmoXRAudio","GX89 output unavailable");
                retry=now+seconds(2);continue;
            }
            uint32_t seq;std::memcpy(&seq,data+20,4);
            uint32_t gap=synced?seq-expected:0;
            if(gap>=0x80000000u){++late;continue;}
            last=now;expected=seq+1;missed+=gap;
            bool ok=true;
            if(!synced){
                // Prime with 15 ms of silence to cushion delivery jitter.
                for(int i=0;i<3 && ok;++i)ok=write(silence);
            }else if(gap && gap<=2){
                for(unsigned i=0;i<gap && ok;++i)ok=write(silence);
            }
            std::memcpy(pcm,data+24,sizeof(pcm));
            if(!ok || !write(pcm)){
                reset(); synced=false; retry=now+milliseconds(200);continue;
            }
            synced=true;
            if(++good==1 || good%1000==0)
                __android_log_print(ANDROID_LOG_INFO,"GizmoXRAudio","GX89 played=%u missing=%u late=%u xruns=%d",
                    good,missed,late,AAudioStream_getXRunCount(stream));
        }
        reset();close(fd);
    }
};
}
namespace GX87 {
// Addresses are stored in network byte order. Zero means no confirmed session.
inline std::atomic<uint32_t> xbox{0};
struct Peer {
    ~Peer(){ xbox.store(0); GX88::state.store(GX88::Reconnecting); }
};
inline bool nonce(char (&msg)[38]){
    unsigned char bytes[16];
    int f=open("/dev/urandom",O_RDONLY|O_CLOEXEC);
    if(f<0)return false;
    const auto n=read(f,bytes,sizeof(bytes));
    close(f);
    if(n!=sizeof(bytes))return false;
    std::memcpy(msg,"GX87:",5);
    for(unsigned i=0;i<16;i++)std::snprintf(msg+5+i*2,3,"%02x",unsigned(bytes[i]));
    return true;
}
struct Route { uint32_t ip,mask; };
inline Route route(){
    ifaddrs* list=nullptr;
    Route result{};
    if(getifaddrs(&list)!=0)return result;
    for(auto* it=list;it;it=it->ifa_next){
        if(!it->ifa_addr || !it->ifa_netmask || it->ifa_addr->sa_family!=AF_INET ||
           !(it->ifa_flags & IFF_UP) || !(it->ifa_flags & IFF_BROADCAST))continue;
        const bool wired=std::strncmp(it->ifa_name,"eth",3)==0;
        if(!wired && std::strncmp(it->ifa_name,"wlan",4)!=0)continue;
        const auto ip=reinterpret_cast<sockaddr_in*>(it->ifa_addr)->sin_addr.s_addr;
        const auto mask=reinterpret_cast<sockaddr_in*>(it->ifa_netmask)->sin_addr.s_addr;
        if(!ip || !mask || ntohl(~mask)<3 || (ntohl(ip)>>16)==0xa9fe)continue;
        result={ip,mask};
        if(wired)break;
    }
    freeifaddrs(list);
    return result;
}
// LAN discovery only. The echoed nonce correlates replies; it is not authentication.
inline bool announce(Route r,const char* msg){
    if(!r.ip)return false;
    int fd=socket(AF_INET,SOCK_DGRAM,0);
    if(fd<0)return false;
    sockaddr_in local{},dst{};
    local.sin_family=dst.sin_family=AF_INET;
    local.sin_addr.s_addr=r.ip;
    dst.sin_addr.s_addr=r.ip | ~r.mask;
    dst.sin_port=htons(9000);
    int yes=1;
    const bool ok=setsockopt(fd,SOL_SOCKET,SO_BROADCAST,&yes,sizeof(yes))==0 &&
        bind(fd,reinterpret_cast<sockaddr*>(&local),sizeof(local))==0 &&
        sendto(fd,msg,37,MSG_DONTWAIT,reinterpret_cast<sockaddr*>(&dst),sizeof(dst))==37;
    close(fd);
    return ok;
}
inline bool confirm(int fd,const char* msg){
    char echo[37];
    size_t used=0;
    const auto end=std::chrono::steady_clock::now()+std::chrono::seconds(2);
    while(used<sizeof(echo)){
        if(std::chrono::steady_clock::now()>=end)return false;
        pollfd p{fd,POLLIN,0};
        if(poll(&p,1,800)<=0)return false;
        auto n=recv(fd,echo+used,sizeof(echo)-used,MSG_DONTWAIT);
        if(n<=0 || std::memcmp(echo+used,msg+used,size_t(n))!=0)return false;
        used+=size_t(n);
    }
    return send(fd,"Y",1,MSG_NOSIGNAL|MSG_DONTWAIT)==1;
}
}
namespace GizmoVideo {
using Clock=std::chrono::steady_clock;
struct FD { int fd; ~FD(){if(fd>=0)close(fd);} };
inline uint32_t U32(const uint8_t* p){return uint32_t(p[0])|(uint32_t(p[1])<<8)|(uint32_t(p[2])<<16)|(uint32_t(p[3])<<24);}
// GX71: service codec output during TCP gaps without sharing the decoder across threads.
inline bool Read71(int fd,uint8_t* p,size_t n,Clock::time_point deadline,
                   Decoder& decoder,bool& decodeOK){
    auto idle=Clock::now()+std::chrono::seconds(30);
    while(n){
        const auto now=Clock::now();
        const auto limit=idle<deadline?idle:deadline;
        if(now>=limit){
            __android_log_print(ANDROID_LOG_ERROR,"GizmoXRVideo","RX EXIT: GX71 read timeout");
            return false;
        }
        const bool pending=decodeOK && decoder.WantsPoll71();
        const auto left=std::chrono::duration_cast<std::chrono::milliseconds>(limit-now).count();
        const int waitMs=pending && left>2 ? 2 : (left>0?int(left):1);
        pollfd socket71{fd,POLLIN,0};
        const int ready=poll(&socket71,1,waitMs);
        if(ready<0){
            if(errno==EINTR)continue;
            __android_log_print(ANDROID_LOG_ERROR,"GizmoXRVideo","GX71 poll errno=%d",errno);
            return false;
        }
        if(pending && !decoder.Drain()){
            decodeOK=false;
            __android_log_print(ANDROID_LOG_ERROR,"GizmoXRDecode","GX71 drain failed");
            return false;
        }
        if(!ready)continue;
        if(socket71.revents&POLLNVAL)return false;
        const auto r=recv(fd,p,n,MSG_DONTWAIT);
        if(r<0 && errno==EINTR)continue;
        if(r<0 && (errno==EAGAIN || errno==EWOULDBLOCK) &&
           !(socket71.revents&(POLLERR|POLLHUP)))continue;
        if(r<=0){
            __android_log_print(ANDROID_LOG_ERROR,"GizmoXRVideo","RX EXIT: recv=%lld errno=%d remaining=%zu",
                                (long long)r,r<0?errno:0,n);
            return false;
        }
        p+=r;
        n-=size_t(r);
        idle=Clock::now()+std::chrono::seconds(30);
    }
    return true;
}
inline void Run(){
FD server{socket(AF_INET,SOCK_STREAM,0)}; if(server.fd<0){GX88::state.store(GX88::ListenerError);return;}
int yes=1; setsockopt(server.fd,SOL_SOCKET,SO_REUSEADDR,&yes,sizeof(yes));
sockaddr_in addr{}; addr.sin_family=AF_INET;addr.sin_port=htons(9002);addr.sin_addr.s_addr=INADDR_ANY;
if(bind(server.fd,reinterpret_cast<sockaddr*>(&addr),sizeof(addr))<0 || listen(server.fd,1)<0){__android_log_print(ANDROID_LOG_ERROR,"GizmoXRVideo","Bind failed");GX88::state.store(GX88::ListenerError);return;}
__android_log_print(ANDROID_LOG_INFO,"GizmoXRVideo","Listening on TCP 9002");
char hello87[38]{};
GX87::Route route87{};
auto next87=Clock::now();
unsigned tries87=0;
bool seen88=false;
for(;;){
    if(Clock::now()>=next87){
        const auto current87=GX87::route();
        if(!hello87[0] || current87.ip!=route87.ip || current87.mask!=route87.mask){
            if(!GX87::nonce(hello87)){std::this_thread::sleep_for(std::chrono::seconds(1));continue;}
            route87=current87;
        }
        const bool sent87=GX87::announce(route87,hello87);
        GX88::state.store(GX88::idle(seen88,sent87));
        if(tries87++%10==0)__android_log_print(ANDROID_LOG_INFO,"GizmoXRVideo",
            "GX87 discovery %s",sent87?"sent":"waiting for LAN or broadcast failed");
        next87=Clock::now()+std::chrono::seconds(1);
    }
    pollfd accept87{server.fd,POLLIN,0};
    if(poll(&accept87,1,250)<=0 || !(accept87.revents&POLLIN))continue;
sockaddr_in peer{};socklen_t plen=sizeof(peer);FD client{accept(server.fd,reinterpret_cast<sockaddr*>(&peer),&plen)};if(client.fd<0){std::this_thread::sleep_for(std::chrono::milliseconds(100));continue;}
const auto ip87=peer.sin_addr.s_addr;
if(!route87.ip || ((ip87^route87.ip)&route87.mask)!=0)continue;
GX88::state.store(GX88::Connecting);
if(!GX87::confirm(client.fd,hello87)){
    GX88::state.store(GX88::idle(seen88,true));
    continue;
}
seen88=true;
GX88::state.store(GX88::Connected);
GX87::Peer peer87;
GX87::xbox.store(ip87);
GX89::Player audio89(ip87,hello87);
hello87[0]=0;
tries87=0;
next87=Clock::now();
__android_log_print(ANDROID_LOG_INFO,"GizmoXRVideo","GX87 Xbox confirmed");
timeval timeout{30,0};setsockopt(client.fd,SOL_SOCKET,SO_RCVTIMEO,&timeout,sizeof(timeout));
__android_log_print(ANDROID_LOG_INFO,"GizmoXRVideo","Xbox connected GX71 pending poll=2ms");
std::vector<uint8_t> data(2097152);uint8_t h[16];unsigned count=0;unsigned long long total=0;
Decoder decoder; bool decodeOK=true; uint64_t lastPts=0; for(;;++count){auto deadline=Clock::now()+std::chrono::seconds(35);if(!Read71(client.fd,h,16,deadline,decoder,decodeOK))break;uint32_t raw=U32(h); bool mono=(raw & 0x80000000u)!=0; bool extended=(raw & 0x40000000u)!=0; uint32_t n=raw & 0x3fffffffu;if(!n||n>data.size()||U32(h+4)!=count){__android_log_print(ANDROID_LOG_ERROR,"GizmoXRVideo","RX EXIT: invalid header size=%u seq=%u expected=%u",n,U32(h+4),count);break;}uint64_t trackingId=0; if(extended){uint8_t meta[8]; if(!Read71(client.fd,meta,8,deadline,decoder,decodeOK))break; trackingId=uint64_t(U32(meta))|(uint64_t(U32(meta+4))<<32);} if(!Read71(client.fd,data.data(),n,deadline,decoder,decodeOK))break;total+=n; lastPts=(uint64_t(U32(h+8))|(uint64_t(U32(h+12))<<32))/10; if(decodeOK && !decoder.Push(data.data(),n,lastPts,mono,trackingId)){decodeOK=false; __android_log_print(ANDROID_LOG_ERROR,"GizmoXRDecode","Decode failed at packet %u",count); __android_log_print(ANDROID_LOG_ERROR,"GizmoXRVideo","GX79 decoder failed, closing session for reconnect"); break;}if((count+1)%300==0)__android_log_print(ANDROID_LOG_INFO,"GizmoXRVideo","Received %u frames",count+1);}
if(decodeOK && count>0)decodeOK=decoder.Finish(lastPts+16667); __android_log_print(ANDROID_LOG_INFO,"GizmoXRDecode","Finished: %u decoded frames, status=%s",decoder.decoded,decodeOK?"OK":"FAILED"); __android_log_print(ANDROID_LOG_INFO,"GizmoXRVideo","Finished: %u frames, %llu bytes",count,total);
}
}
inline void Start(){static bool started=false;if(!started){started=true;std::thread(Run).detach();}}
}