#pragma once
#include <cstdint>
#include <cstddef>
using rmt_channel_handle_t = void *;
using rmt_encoder_handle_t = void *;
struct rmt_symbol_word_t { uint32_t val; };
using EncodeCallback = size_t (*)(const void *,size_t,size_t,size_t,rmt_symbol_word_t *,bool *,void *);
struct rmt_tx_channel_config_t {
 int gpio_num,clk_src; uint32_t resolution_hz;
 size_t mem_block_symbols,trans_queue_depth; int intr_priority;
};
struct rmt_simple_encoder_config_t { EncodeCallback callback; void *arg; size_t min_chunk_size; };
struct rmt_transmit_config_t { int loop_count; };
constexpr int RMT_CLK_SRC_DEFAULT = 0;
extern unsigned starts,stops,enables;
extern EncodeCallback callback;
extern rmt_symbol_word_t hardwareBuffer[48];
inline int rmt_new_tx_channel(const rmt_tx_channel_config_t *cfg,rmt_channel_handle_t *out) {
 assert(cfg->mem_block_symbols==48&&cfg->resolution_hz==1000000);
 *out=reinterpret_cast<void *>(1);return 0;
}
inline int rmt_new_simple_encoder(const rmt_simple_encoder_config_t *cfg,rmt_encoder_handle_t *out) {
 assert(cfg->min_chunk_size==24);callback=cfg->callback;
 *out=reinterpret_cast<void *>(2);return 0;
}
inline int rmt_enable(rmt_channel_handle_t) {++enables;return 0;}
inline int rmt_disable(rmt_channel_handle_t) {++stops;return 0;}
inline int rmt_transmit(rmt_channel_handle_t,rmt_encoder_handle_t,const void *data,size_t bytes,const rmt_transmit_config_t *cfg) {
 ++starts;assert(cfg->loop_count==0);
 bool done=false;
 assert(callback(data,bytes,0,48,hardwareBuffer,&done,nullptr)==24&&!done);
 assert(callback(data,bytes,24,24,hardwareBuffer+24,&done,nullptr)==24&&!done);
 return 0;
}
