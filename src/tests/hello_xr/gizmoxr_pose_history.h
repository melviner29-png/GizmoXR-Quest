#pragma once
#include <openxr/openxr.h>
#include <cstdint>
#include <mutex>
namespace GX56 {
struct PoseEntry { uint64_t id=0; XrQuaternionf orientation{}; int64_t timeUs=0; };
inline PoseEntry history[256]{};
inline std::mutex historyMutex;
inline void Store(uint64_t id,const XrQuaternionf& q,int64_t timeUs){
    if(!id)return;
    std::lock_guard<std::mutex> lock(historyMutex);
    history[id%256]={id,q,timeUs};
}
inline bool Lookup(uint64_t id,PoseEntry& out){
    if(!id)return false;
    std::lock_guard<std::mutex> lock(historyMutex);
    const auto& entry=history[id%256];
    if(entry.id!=id)return false;
    out=entry;return true;
}
inline void Clear(){
    std::lock_guard<std::mutex> lock(historyMutex);
    for(auto& entry:history)entry=PoseEntry{};
}
}
