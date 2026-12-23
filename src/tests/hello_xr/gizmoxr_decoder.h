#pragma once
#include "gizmoxr_frames.h"
#include <media/NdkMediaCodec.h>
#include <media/NdkMediaFormat.h>
#include <android/log.h>
#include <chrono>
#include <cstdint>
#include <cstring>
#include <vector>
namespace GizmoVideo {
class Decoder {
    // Decoder input and output are handled on the same receiver thread.
    struct Stamp { int64_t pts, start; bool mono; uint64_t trackingId; };
    Stamp pending[64]{};
    unsigned nextStamp=0, misses=0;
    GX42::Metric decode, arrivals, inputWait, gx84DecoderLock;
    int64_t receivedUs=0;
    // GX65: bracket when output could first have been collected.
    int64_t lastEmpty65=0;
    // GX69: observe the first ordinary Annex B slice per packet, without changing it.
    unsigned counts69[6]={}, packets69=0;
    static int slice69(const uint8_t* data,size_t n){
        for(size_t i=0;i+4<n && i<65536;++i){
            if(data[i] || data[i+1] || data[i+2]!=1)continue;
            const unsigned type=data[i+3]&31;
            if(type!=1 && type!=5)continue;
            uint8_t rbsp[16]={};
            unsigned bytes=0,zeros=0,bit=0;
            for(size_t j=i+4;j<n && bytes<sizeof(rbsp);++j){
                const auto b=data[j];
                if(zeros>=2 && b==3){zeros=0;continue;}
                if(zeros>=2 && b==1)break;
                rbsp[bytes++]=b;
                zeros=b==0?zeros+1:0;
            }
            auto readBit=[&]()->int{
                if(bit>=bytes*8)return -1;
                unsigned pos=bit++;
                return (rbsp[pos/8]>>(7-pos%8))&1;
            };
            auto readUE=[&]()->int{
                unsigned z=0;
                int b=readBit();
                while(b==0 && z<24){++z;b=readBit();}
                if(b!=1)return -1;
                int v=1;
                for(unsigned k=0;k<z;++k){
                    b=readBit(); if(b<0)return -1;
                    v=2*v+b;
                }
                return v-1;
            };
            if(readUE()<0)return 5;
            int s=readUE();
            return s>=0 && s<=9?s%5:5;
        }
        return 5;
    }
    void observe69(const uint8_t* data,size_t n){
        ++counts69[slice69(data,n)];
        if(++packets69==300){
            __android_log_print(ANDROID_LOG_INFO,"GizmoXRDecode",
                "GX69 packets=300 P=%u B=%u I=%u SP=%u SI=%u unknown=%u",
                counts69[0],counts69[1],counts69[2],counts69[3],counts69[4],counts69[5]);
            for(auto& c:counts69)c=0;
            packets69=0;
        }
    }
    unsigned samples65=0, newerSum65=0, newerMax65=0, noPoll65=0;
    double beforeEmpty65=0, afterEmpty65=0;
    void measure65(int64_t start65, int64_t end65) {
        unsigned newer65=0;
        for(const auto& slot65: pending)
            if(slot65.start>start65) ++newer65;
        newerSum65+=newer65;
        if(newer65>newerMax65) newerMax65=newer65;
        const bool polled65=lastEmpty65>start65 && lastEmpty65<=end65;
        if(!polled65) ++noPoll65;
        const auto split65=polled65?lastEmpty65:start65;
        beforeEmpty65+=double(split65-start65)/1000.0;
        afterEmpty65+=double(end65-split65)/1000.0;
        if(++samples65==300){
            __android_log_print(ANDROID_LOG_INFO,"GX65",
                "matched=300 newerAvg=%.2f newerMax=%u toLastEmptyMs=%.2f finalWindowMs=%.2f noEmpty=%u",
                newerSum65/300.0,newerMax65,beforeEmpty65/300.0,afterEmpty65/300.0,noPoll65);
            samples65=newerSum65=newerMax65=noPoll65=0;
            beforeEmpty65=afterEmpty65=0;
        }
    }
    void onOutput(int64_t pts) {
        for(auto& s: pending) {
            if(s.start && s.pts==pts) {
                const auto end65=GX42::nowUs();
                decode.record("codec_queue_to_dequeue",end65-s.start);
                measure65(s.start,end65);
                const auto gx84Before = GX42::nowUs();
                int64_t gx84Wait = 0;
                {std::lock_guard<std::mutex> lock(readerMutex);
                gx84Wait = GX42::nowUs() - gx84Before;
                frameModes[pts*1000]=s.mono; frameTrackingIds[pts*1000]=s.trackingId; while(frameTrackingIds.size()>128)frameTrackingIds.erase(frameTrackingIds.begin()); while(frameModes.size()>128)frameModes.erase(frameModes.begin());}
                gx84DecoderLock.record("GX84_decoder_lock", gx84Wait);
                s.start=0;
                return;
            }
        }
        ++misses;
    }
AImageReader* reader=nullptr; AMediaCodec* codec=nullptr; bool started=false; bool eos=false;
public:
unsigned decoded=0;
// Stop frequent polling on a stalled stream or an unmatched timestamp.
bool WantsPoll71() const {
    if(!started || eos)return false;
    const auto now=GX42::nowUs();
    for(const auto& stamp:pending)
        if(stamp.start && now-stamp.start<100000)return true;
    return false;
}
~Decoder(){ClearReader(reader);if(codec){if(started)AMediaCodec_stop(codec);AMediaCodec_delete(codec);}if(reader)AImageReader_delete(reader);}
bool Init(const uint8_t* data,size_t n){
std::vector<uint8_t> sps,pps;
for(size_t i=0;i+3<n;){size_t k=0;if(i+4<n && !data[i] && !data[i+1] && !data[i+2] && data[i+3]==1)k=4;else if(!data[i] && !data[i+1] && data[i+2]==1)k=3;if(!k){++i;continue;}size_t a=i+k,b=a+1;while(b+2<n && !(data[b]==0 && data[b+1]==0 && (data[b+2]==1 || (b+3<n && data[b+2]==0 && data[b+3]==1))))++b;if(b+2>=n)b=n;unsigned type=data[a]&31;if(type==7 || type==8){auto& v=type==7?sps:pps;v={0,0,0,1};v.insert(v.end(),data+a,data+b);}i=b;}
if(sps.empty() || pps.empty()){__android_log_print(ANDROID_LOG_ERROR,"GizmoXRDecode","Missing SPS/PPS");return false;}
// GX69: SPS only, including the Annex B prefix. No picture data.
for(size_t offset69=0;offset69<sps.size() && offset69<1024;offset69+=32){
    char hex69[65]={};
    const char* digits69="0123456789abcdef";
    for(size_t k=0;k<32 && offset69+k<sps.size();++k){
        const unsigned b=sps[offset69+k];
        hex69[2*k]=digits69[b>>4];
        hex69[2*k+1]=digits69[b&15];
    }
    __android_log_print(ANDROID_LOG_INFO,"GizmoXRDecode","GX69 SPS offset=%u size=%u hex=%s",
        unsigned(offset69),unsigned(sps.size()),hex69);
}
const char* const low68="c2.qti.avc.decoder.low_latency";
auto try68=[&](bool named68, bool order85)->bool {
    const char* label68=named68?low68:"automatic AVC";
    codec=named68?AMediaCodec_createCodecByName(low68):AMediaCodec_createDecoderByType("video/avc");
    if(!codec){
        __android_log_print(ANDROID_LOG_ERROR,"GizmoXRDecode","GX68 create failed: %s",label68);
        return false;
    }
    auto* fmt=AMediaFormat_new();
    if(!fmt) return false;
    AMediaFormat_setString(fmt,"mime","video/avc");
    AMediaFormat_setInt32(fmt,"low-latency",1);
    AMediaFormat_setInt32(fmt,"vendor.qti-ext-dec-low-latency.enable",1);
    if(order85)
        AMediaFormat_setInt32(fmt,"vendor.qti-ext-dec-picture-order.enable",1);
    AMediaFormat_setInt32(fmt,"width",1920);
    AMediaFormat_setInt32(fmt,"height",1080);
    AMediaFormat_setBuffer(fmt,"csd-0",sps.data(),sps.size());
    AMediaFormat_setBuffer(fmt,"csd-1",pps.data(),pps.size());
    ANativeWindow* window=nullptr;
    if(AImageReader_newWithUsage(1920,1080,AIMAGE_FORMAT_PRIVATE,AHARDWAREBUFFER_USAGE_GPU_SAMPLED_IMAGE,4,&reader)!=AMEDIA_OK ||
       !reader || AImageReader_getWindow(reader,&window)!=AMEDIA_OK || !window){
        AMediaFormat_delete(fmt);
        __android_log_print(ANDROID_LOG_ERROR,"GizmoXRDecode","GX68 reader failed: %s",label68);
        return false;
    }
    auto status68=AMediaCodec_configure(codec,fmt,window,nullptr,0);
    AMediaFormat_delete(fmt);
    if(status68!=AMEDIA_OK){
        __android_log_print(ANDROID_LOG_ERROR,"GizmoXRDecode","GX68 configure failed: %s status=%d",label68,int(status68));
        return false;
    }
    status68=AMediaCodec_start(codec);
    if(status68!=AMEDIA_OK){
        __android_log_print(ANDROID_LOG_ERROR,"GizmoXRDecode","GX68 start failed: %s status=%d",label68,int(status68));
        return false;
    }
    started=true;
    SetReader(reader);
    __android_log_print(ANDROID_LOG_INFO,"GizmoXRDecode","GX68 started: %s 1920x1080",label68);
    return true;
};
// GX86: test picture order on the named decoder, keeping GX85 startup as fallback.
if(try68(true,true)){
    __android_log_print(ANDROID_LOG_INFO,"GizmoXRDecode","GX86 named AVC started: picture-order requested=1");
    return true;
}
if(codec){
    AMediaCodec_delete(codec);
    codec=nullptr;
    if(reader){AImageReader_delete(reader);reader=nullptr;}
    __android_log_print(ANDROID_LOG_WARN,"GizmoXRDecode","GX86 retry named AVC with GX85 settings");
    if(try68(true,false)) return true;
}
if(codec){AMediaCodec_delete(codec);codec=nullptr;}
if(reader){AImageReader_delete(reader);reader=nullptr;}
__android_log_print(ANDROID_LOG_INFO,"GizmoXRDecode","GX68 fallback to automatic AVC");
if(try68(false,true)){
    __android_log_print(ANDROID_LOG_INFO,"GizmoXRDecode","GX85 started: picture-order requested=1");
    return true;
}
if(codec){AMediaCodec_delete(codec);codec=nullptr;}
if(reader){AImageReader_delete(reader);reader=nullptr;}
__android_log_print(ANDROID_LOG_WARN,"GizmoXRDecode","GX85 startup failed, retrying GX84 settings");
return try68(false,false);
}
bool Drain(int64_t timeout=0){for(;;){AMediaCodecBufferInfo info{};const auto poll65=GX42::nowUs();auto i=AMediaCodec_dequeueOutputBuffer(codec,&info,timeout);timeout=0;if(i>=0){if(info.size>0 && !(info.flags&AMEDIACODEC_BUFFER_FLAG_CODEC_CONFIG)){onOutput(info.presentationTimeUs);
++decoded;
if(decoded%300==0)__android_log_print(ANDROID_LOG_INFO,"GX42","decoded=%u unmatched=%u",decoded,misses);
if(decoded%300==0)__android_log_print(ANDROID_LOG_INFO,"GizmoXRDecode","Decoded %u frames",decoded);}eos=(info.flags&AMEDIACODEC_BUFFER_FLAG_END_OF_STREAM)!=0;if(AMediaCodec_releaseOutputBuffer(codec,i,info.size>0 && !(info.flags&AMEDIACODEC_BUFFER_FLAG_CODEC_CONFIG))!=AMEDIA_OK)return false;if(eos)return true;}else if(i==AMEDIACODEC_INFO_OUTPUT_FORMAT_CHANGED){auto* f=AMediaCodec_getOutputFormat(codec);if(f){__android_log_print(ANDROID_LOG_INFO,"GizmoXRDecode","Output: %s",AMediaFormat_toString(f));AMediaFormat_delete(f);}}else if(i==AMEDIACODEC_INFO_TRY_AGAIN_LATER){lastEmpty65=poll65;return true;}else if(i!=-3)return false;}}
bool Queue(const uint8_t* data,size_t n,uint64_t pts,uint32_t flags=0,bool mono=false,uint64_t trackingId=0){auto deadline=std::chrono::steady_clock::now()+std::chrono::seconds(2);while(std::chrono::steady_clock::now()<deadline){if(!Drain())return false;auto i=AMediaCodec_dequeueInputBuffer(codec,5000);if(i>=0){size_t cap=0;auto* buf=AMediaCodec_getInputBuffer(codec,i,&cap);if(n>cap || (n && !buf))return false;if(n)std::memcpy(buf,data,n);const auto before=GX42::nowUs();
if(AMediaCodec_queueInputBuffer(codec,i,0,n,pts,flags)!=AMEDIA_OK)return false;
if(n) {
    pending[nextStamp++ % 64]={static_cast<int64_t>(pts),before,mono,trackingId};
    inputWait.record("receive_to_queue",before-receivedUs);
}
return true;}if(i!=AMEDIACODEC_INFO_TRY_AGAIN_LATER)return false;}return false;}
// GX70 experiment for the exact GX66 Main 4.2 SPS captured by GX69.
// Rewrite before Init and Queue so codec config and inline SPS agree.
static bool gx70Sps(const uint8_t* p,size_t n,std::vector<uint8_t>& dst){
    static const uint8_t src[]={0x67,0x4d,0x00,0x2a,0x93,0x40,0x3c,0x01,0x13,0xf2,0xa0};
    // VUI bitstream restrictions: reorder=0, max_dec_frame_buffering=1.
    static const uint8_t repl[]={0x67,0x4d,0x00,0x2a,0x93,0x40,0x3c,0x01,0x13,0xf2,0xc0,0x3c,0x22,0x11,0xa8};
    size_t last=0;
    for(size_t i=0;i+3<n;++i){
        if(p[i] || p[i+1] || p[i+2]!=1)continue;
        const size_t a=i+3;
        const unsigned type=p[a]&31;
        if(type==1 || type==5)break;
        if(type!=7 || n-a<sizeof(src) || std::memcmp(p+a,src,sizeof(src)))continue;
        const size_t end=a+sizeof(src);
        size_t j=end;
        while(j<n && !p[j])++j;
        if(j<n && (j-end<2 || p[j]!=1))continue;
        dst.insert(dst.end(),p+last,p+a);
        dst.insert(dst.end(),repl,repl+sizeof(repl));
        last=end;
        i=end-1;
    }
    if(!last)return false;
    dst.insert(dst.end(),p+last,p+n);
    return true;
}
bool Push(const uint8_t* data,size_t n,uint64_t pts,bool mono=false,uint64_t trackingId=0){receivedUs=GX42::nowUs();
arrivals.tick("arrival_interval",receivedUs);
observe69(data,n);
std::vector<uint8_t> adjusted70;
const bool changed70=gx70Sps(data,n,adjusted70);
if(changed70){data=adjusted70.data();n=adjusted70.size();}
if(!started)__android_log_print(ANDROID_LOG_INFO,"GizmoXRDecode","GX70 startup SPS=%s",changed70?"reorder0-buffer1":"unchanged");
if(!started && !Init(data,n))return false;return Queue(data,n,pts,0,mono,trackingId) && Drain();}
bool Finish(uint64_t pts){if(!started || !Queue(nullptr,0,pts,AMEDIACODEC_BUFFER_FLAG_END_OF_STREAM))return false;auto deadline=std::chrono::steady_clock::now()+std::chrono::seconds(5);while(!eos && std::chrono::steady_clock::now()<deadline){if(!Drain(10000))return false;}return eos;}
};
}