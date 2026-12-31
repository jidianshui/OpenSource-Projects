#ifndef HISTORY_H
#define HISTORY_H
#include <stdint.h>

/* STM32F103C8: four 1 KiB pages after the 60 KiB application.
 * Each page is an independent newest-first snapshot. The commit halfword
 * is written last. No writes at startup or during normal sampling. */
#define LOG_BASE 0x0800F000UL
#define LOG_PAGES 4U
#define LOG_WORDS 512U
#define LOG_LIMIT 100U
#define LOG_TAG 0xA731U
#define LOG_COMMIT 0x3C5AU
#define LOG_CRC 510U
#define LOG_DONE 511U
#define LOG_ERRORS (FLASH_SR_PGERR | FLASH_SR_WRPRTERR)
typedef struct { uint32_t id; uint16_t hr, o2; } Reading;
static Reading records[LOG_LIMIT];
static unsigned record_count, active_page=LOG_PAGES;
static uint32_t generation;
static uint16_t image[LOG_WORDS];
static int storage_warning;

static const volatile uint16_t *page_ptr(unsigned page)
{
    return (const volatile uint16_t *)(LOG_BASE+page*1024U);
}

static uint32_t pair32(const volatile uint16_t *w)
{
    return (uint32_t)w[0] | ((uint32_t)w[1]<<16);
}

static uint16_t checksum(const volatile uint16_t *w,unsigned length)
{
    uint16_t c=0xffff;
    unsigned i,b;
    for(i=0;i<length;++i) {
        c^=w[i];
        for(b=0;b<16;++b) c=(uint16_t)((c<<1)^((c&0x8000U)?0x1021U:0U));
    }
    return c;
}

static int valid_page(const volatile uint16_t *w)
{
    unsigned i;
    if(w[LOG_DONE]!=LOG_COMMIT || w[0]!=LOG_TAG || w[1]>LOG_LIMIT ||
       w[LOG_CRC]!=checksum(w,4+4*w[1])) return 0;
    for(i=4;i<4U+4U*w[1];i+=4) {
        if(!pair32(w+i) || w[i+2]<40 || w[i+2]>185 ||
           w[i+3]<70 || w[i+3]>100) return 0;
    }
    return 1;
}

static void load_history(void)
{
    unsigned p,i;
    const volatile uint16_t *w;
    uint32_t seq;
    record_count=0; active_page=LOG_PAGES; generation=0;
    storage_warning=0;
    for(p=0;p<LOG_PAGES;++p) {
        w=page_ptr(p);
        if(!valid_page(w)) {
            if(w[LOG_DONE]==LOG_COMMIT) storage_warning=1;
            continue;
        }
        seq=pair32(w+2);
        if(active_page==LOG_PAGES || (int32_t)(seq-generation)>0) {
            generation=seq; active_page=p;
        }
    }
    if(active_page==LOG_PAGES) return;
    w=page_ptr(active_page);
    record_count=w[1];
    for(i=0;i<record_count;++i) {
        records[i].id=pair32(w+4+4*i);
        records[i].hr=w[6+4*i];
        records[i].o2=w[7+4*i];
    }
}

static int flash_ready(void)
{
    unsigned timeout=1000000U;
    while(FLASH->SR & FLASH_SR_BSY) if(!--timeout) return 0;
    return 1;
}

static int erase_log_page(unsigned p)
{
    unsigned i;
    const volatile uint16_t *w;
    if(p>=LOG_PAGES || p==active_page || !flash_ready()) return 0;
    w=page_ptr(p);
    for(i=0;i<LOG_WORDS;++i) if(w[i]!=0xffff) break;
    if(i==LOG_WORDS) return 1;
    FLASH->SR=LOG_ERRORS|FLASH_SR_EOP;
    FLASH->CR=FLASH_CR_PER;
    FLASH->AR=(uint32_t)w;
    FLASH->CR=FLASH_CR_PER|FLASH_CR_STRT;
    if(!flash_ready()) return 0;
    FLASH->CR=0;
    if(FLASH->SR & LOG_ERRORS) return 0;
    for(i=0;i<LOG_WORDS;++i) if(w[i]!=0xffff) return 0;
    return 1;
}

static int commit_page(unsigned p)
{
    unsigned i;
    volatile uint16_t *w;
    if(!erase_log_page(p)) return 0;
    w=(volatile uint16_t *)(LOG_BASE+p*1024U);
    FLASH->SR=LOG_ERRORS|FLASH_SR_EOP;
    for(i=0;i<LOG_WORDS;++i) {
        if(image[i]==0xffff) continue;
        FLASH->CR=FLASH_CR_PG;
        w[i]=image[i];
        if(!flash_ready()) return 0;
        FLASH->CR=0;
        if((FLASH->SR & LOG_ERRORS) || w[i]!=image[i]) return 0;
    }
    return valid_page(w);
}

/* Result 2 means logical clear succeeded but physical cleanup was incomplete. */
static int store_history(int clear,unsigned hr,unsigned o2)
{
    uint32_t seq=generation+1U,id=record_count ? records[0].id+1U : 1U;
    unsigned i,p,n,ok,clean=1;
    if(!clear && (!id || hr<40 || hr>185 || o2<70 || o2>100)) return 0;
    n=clear ? 0 : (record_count<LOG_LIMIT ? record_count+1 : LOG_LIMIT);
    for(i=0;i<LOG_WORDS;++i) image[i]=0xffff;
    image[0]=LOG_TAG; image[1]=(uint16_t)n;
    image[2]=(uint16_t)seq; image[3]=(uint16_t)(seq>>16);
    for(i=0;i<n;++i) {
        if(i) { id=records[i-1].id; hr=records[i-1].hr; o2=records[i-1].o2; }
        image[4+i*4]=(uint16_t)id; image[5+i*4]=(uint16_t)(id>>16);
        image[6+i*4]=(uint16_t)hr; image[7+i*4]=(uint16_t)o2;
    }
    image[LOG_CRC]=checksum(image,4+4*n);
    image[LOG_DONE]=LOG_COMMIT;
    p=active_page==LOG_PAGES ? 0 : (active_page+1)%LOG_PAGES;
    if(!flash_ready()) return 0;
    if(FLASH->CR & FLASH_CR_LOCK) {
        FLASH->KEYR=0x45670123U;
        FLASH->KEYR=0xCDEF89ABU;
    }
    if(FLASH->CR & FLASH_CR_LOCK) return 0;
    ok=commit_page(p);
    if(ok && clear) {
        active_page=p;
        for(i=0;i<LOG_PAGES;++i)
            if(i!=p && !erase_log_page(i)) clean=0;
    }
    FLASH->CR=FLASH_CR_LOCK;
    load_history();
    if(!ok || active_page!=p || generation!=seq || record_count!=n) return 0;
    return clean ? 1 : 2;
}
#endif
