#pragma once
#include <arpa/inet.h>
#include <cassert>
#include <cstdint>
using esp_ping_handle_t=void*;
using ip_addr_t=uint32_t;
constexpr int ESP_OK=0, ESP_PING_COUNT_INFINITE=0, ESP_PING_PROF_IPADDR=1;
#define ESP_PING_DEFAULT_CONFIG() {}
#define ip_addr_set_ip4_u32(p,ip) (*(p)=(ip))
#define ip_2_ip4(p) (p)
#define ip4_addr_get_u32(p) (*(p))
#define IP_IS_V4(p) true
struct esp_ping_config_t {uint32_t count,interval_ms,timeout_ms,target_addr;};
struct esp_ping_callbacks_t {
    void* cb_args;
    void (*on_ping_success)(esp_ping_handle_t,void*);
    void (*on_ping_end)(esp_ping_handle_t,void*);
};
namespace fakeping {
inline esp_ping_callbacks_t cb{};
inline uint32_t peer,from;
inline unsigned starts,stops,deleted;
inline void reply(uint32_t addr){from=addr;cb.on_ping_success(&cb,cb.cb_args);}
inline void end(){cb.on_ping_end(&cb,cb.cb_args);}
}
inline int esp_ping_new_session(const esp_ping_config_t* cfg,const esp_ping_callbacks_t* callbacks,esp_ping_handle_t* handle){
    fakeping::peer=cfg->target_addr;fakeping::cb=*callbacks;*handle=&fakeping::cb;return 0;
}
inline int esp_ping_get_profile(esp_ping_handle_t,int,void* addr,size_t size){
    assert(size==sizeof(uint32_t));*static_cast<uint32_t*>(addr)=fakeping::from;return 0;
}
inline int esp_ping_start(esp_ping_handle_t){++fakeping::starts;return 0;}
inline int esp_ping_stop(esp_ping_handle_t){++fakeping::stops;return 0;}
inline int esp_ping_delete_session(esp_ping_handle_t){++fakeping::deleted;return 0;}
