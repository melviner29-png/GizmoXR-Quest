#pragma once
#include <atomic>
namespace GX88 {
enum State { Searching, Connecting, Connected, Reconnecting, Network, ListenerError, Waiting, GraphicsError };
inline std::atomic<State> state{Searching};
inline State idle(bool seen, bool sent){
    return !sent ? Network : seen ? Reconnecting : Searching;
}
}
