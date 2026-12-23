#pragma once
#include "gizmoxr_timing.h"
#include <media/NdkImageReader.h>
#include <android/hardware_buffer.h>
#include <mutex>
#include <map>
#include <cstdint>
namespace GizmoVideo {
inline std::mutex readerMutex;
inline AImageReader* activeReader=nullptr; inline std::map<int64_t,bool> frameModes;
inline std::map<int64_t,uint64_t> frameTrackingIds;
inline void SetReader(AImageReader* r){std::lock_guard<std::mutex> lock(readerMutex);frameModes.clear();frameTrackingIds.clear();activeReader=r;}
inline void ClearReader(AImageReader* r){std::lock_guard<std::mutex> lock(readerMutex);if(activeReader==r){activeReader=nullptr;frameModes.clear();frameTrackingIds.clear();}}
}