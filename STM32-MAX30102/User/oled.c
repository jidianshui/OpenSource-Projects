#include "stm32f10x.h"
#include "oled.h"

#define SCL GPIO_Pin_10
#define SDA GPIO_Pin_11
#define HIGH(pin) GPIO_SetBits(GPIOB, (pin))
#define LOW(pin)  GPIO_ResetBits(GPIOB, (pin))

/* U7: GND, 3V3, PB10 (SCL), PB11 (SDA). 7-bit address. */
volatile uint8_t oled_address;
static uint8_t address;

/* HSI 8 MHz, SysTick without interrupts. */
void Delay_us(uint32_t us)
{
    SysTick->LOAD = us * 8U - 1U;
    SysTick->VAL = 0;
    SysTick->CTRL = SysTick_CTRL_CLKSOURCE_Msk | SysTick_CTRL_ENABLE_Msk;
    while (!(SysTick->CTRL & SysTick_CTRL_COUNTFLAG_Msk)) {}
    SysTick->CTRL = 0;
}

static void stop(void)
{
    LOW(SDA); Delay_us(5);
    HIGH(SCL); Delay_us(5);
    HIGH(SDA); Delay_us(5);
}

static uint8_t send(uint8_t value)
{
    uint8_t mask, ack;
    for (mask = 0x80; mask; mask >>= 1) {
        if (value & mask) HIGH(SDA);
        else LOW(SDA);
        Delay_us(5);
        HIGH(SCL); Delay_us(5);
        LOW(SCL); Delay_us(5);
    }
    HIGH(SDA); Delay_us(5);
    HIGH(SCL); Delay_us(5);
    ack = GPIO_ReadInputDataBit(GPIOB, SDA) == Bit_RESET;
    LOW(SCL); Delay_us(5);
    return ack;
}

static uint8_t start(void)
{
    HIGH(SDA); HIGH(SCL); Delay_us(5);
    LOW(SDA); Delay_us(5);
    LOW(SCL); Delay_us(5);
    return send((uint8_t)(address << 1));
}

static uint8_t probe(uint8_t addr)
{
    uint8_t ack;
    address = addr;
    HIGH(SCL | SDA); Delay_us(10);
    if (!GPIO_ReadInputDataBit(GPIOB, SDA) || !GPIO_ReadInputDataBit(GPIOB, SCL)) return 0;
    ack = start();
    stop();
    return ack;
}

static void page_start(uint8_t page, uint8_t x)
{
    start(); send(0x00);
    send(0xB0 | page); send(x & 15); send(0x10 | (x >> 4));
    stop();
    start(); send(0x40);
}

void OLED_Init(void)
{
    static const uint8_t init[] = {
        0xAE,0xD5,0x80,0xA8,0x3F,0xD3,0,0x40,0x8D,0x14,
        0x20,0x02,0xA1,0xC8,0xDA,0x12,0x81,0x7F,0xD9,0xF1,
        0xDB,0x40,0xA4,0xA6,0x2E
    };
    GPIO_InitTypeDef io;
    unsigned i, page;
    RCC_APB2PeriphClockCmd(RCC_APB2Periph_GPIOB, ENABLE);
    HIGH(SCL | SDA);
    io.GPIO_Pin = SCL | SDA;
    io.GPIO_Mode = GPIO_Mode_Out_OD;
    io.GPIO_Speed = GPIO_Speed_2MHz;
    GPIO_Init(GPIOB, &io);
    Delay_us(300000);
    oled_address = 0;
    while (!probe(0x3C) && !probe(0x3D)) Delay_us(100000);
    oled_address = address;
    start(); send(0);
    for (i = 0; i < sizeof(init); ++i) send(init[i]);
    stop();
    for (page = 0; page < 8; ++page) {
        page_start((uint8_t)page, 0);
        for (i = 0; i < 128; ++i) send(0);
        stop();
    }
    start(); send(0); send(0xAF); stop();
}

/* Four rows of ten characters. Pad short messages to erase old digits. */
    static const char keys[] = " -:0123456789AEHIKORSTWXLDMFBCNUPG%J";
    static const uint8_t glyph[][5] = {
        {0,0,0,0,0}, {8,8,8,8,8}, {0,0,0x36,0,0},
        {0x3E,0x51,0x49,0x45,0x3E}, {0,0x42,0x7F,0x40,0},
        {0x42,0x61,0x51,0x49,0x46}, {0x21,0x41,0x45,0x4B,0x31},
        {0x18,0x14,0x12,0x7F,0x10}, {0x27,0x45,0x45,0x45,0x39},
        {0x3C,0x4A,0x49,0x49,0x30}, {1,0x71,9,5,3},
        {0x36,0x49,0x49,0x49,0x36}, {6,0x49,0x49,0x29,0x1E},
        {0x7E,0x11,0x11,0x11,0x7E}, {0x7F,0x49,0x49,0x49,0x41},
        {0x7F,8,8,8,0x7F}, {0,0x41,0x7F,0x41,0},
        {0x7F,8,0x14,0x22,0x41}, {0x3E,0x41,0x41,0x41,0x3E},
        {0x7F,9,0x19,0x29,0x46}, {0x46,0x49,0x49,0x49,0x31},
        {1,1,0x7F,1,1}, {0x3F,0x40,0x38,0x40,0x3F},
        {0x63,0x14,8,0x14,0x63},
        {0x7F,0x40,0x40,0x40,0x40}, {0x7F,0x41,0x41,0x22,0x1C},
        {0x7F,2,0x0C,2,0x7F}, {0x7F,9,9,9,1},
        {0x7F,0x49,0x49,0x49,0x36}, {0x3E,0x41,0x41,0x41,0x22},
        {0x7F,2,4,8,0x7F}, {0x3F,0x40,0x40,0x40,0x3F},
        {0x7F,9,9,9,6}, {0x3E,0x41,0x49,0x49,0x7A},
        {0x63,0x13,8,0x64,0x63}, {0x20,0x40,0x41,0x3F,1}
    };
void OLED_Line(uint8_t row, const char *text)
{
    unsigned half, i, k, col, bit, pixels;
    if (row >= 4) return;
    for (half = 0; half < 2; ++half) {
        const char *ptr = text;
        page_start((uint8_t)(2 * row + half), 0);
        for(i=0;i<4;++i) send(0);
        for (i = 0; i < 10; ++i) {
            char ch = *ptr ? *ptr++ : ' ';
            for (k = 0; keys[k] && keys[k] != ch; ++k) {}
            if (!keys[k]) k = 0;
            for (col = 0; col < 5; ++col) {
                pixels = 0;
                for (bit = 0; bit < 7; ++bit)
                    if (glyph[k][col] & (1U << bit)) pixels |= 3U << (2 * bit);
                send((uint8_t)(pixels >> (8 * half)));
                send((uint8_t)(pixels >> (8 * half)));
            }
            send(0); send(0);
        }
        for(i=0;i<4;++i) send(0);
        stop();
    }
}

/* Render the most recent 5.12 s with vertical segments between samples. */
void OLED_Wave(const int32_t *wave, unsigned start)
{
    static uint16_t pixels[128];
    unsigned i, y, prev=0, a, b;
    int32_t lo=-50,hi=50,v;
    for(i=0;i<128;++i) {
        if(wave[i]<lo) lo=wave[i];
        if(wave[i]>hi) hi=wave[i];
    }
    for(i=0;i<128;++i) {
        v=wave[(start+i)&127];
        y=1+(unsigned)((hi-v)*13/(hi-lo));
        if(!i) prev=y;
        a=y<prev?y:prev; b=y>prev?y:prev;
        pixels[i]=(uint16_t)((1U<<(b+1))-(1U<<a));
        prev=y;
    }
    for(a=0;a<2;++a) {
        page_start((uint8_t)(6+a),0);
        for(i=0;i<128;++i) send((uint8_t)(pixels[i]>>(8*a)));
        stop();
    }
}


#include "menu_font.h"
/* Title, three choices, labels, measurement states and mode names. */
static const uint8_t labels[][5]={
    {1,2,3,4,0},
    {5,6,1,2,0},
    {7,8,9,10,0},
    {7,8,11,12,0},
    {9,10,0},
    {11,12,0},
    {13,14,15,16,0},
    {17,18,19,20,0},
    {21,22,23,0},
    {24,25,23,0},
    {26,27,28,29,0},
    {30,31,32,33,0},
    {26,27,34,35,0},
    {26,27,36,37,0},
    {5,6,0},
    {9,10,0},
    {11,12,0},
    {38,39,40,41,0},
    {42,43,24,25,0},
    {44,45,46,47,0},
    {48,49,46,47,0},
    {50,51,26,52,0},
    {53,54,46,47,0},
    {55,27,0},
    {56,57,0},
    {58,0},
    {59,60,0},
    {61,62,48,49,0},
    {63,64,0},
    {65,66,0},
    {30,67,68,69,0},
    {70,71,36,72,0},
    {30,67,73,74,0},
    {75,48,49,0},
    {48,49,73,74,0},
    {67,76,77,78,0},
    {75,79,0},
    {80,81,0},
    {13,82,24,25,0},
    {24,25,46,47,0},
    {46,47,77,78,0},
    {48,83,84,85,0},
    {75,30,67,0},
    {86,87,0},
    {61,62,0},
    {75,88,89,90,0},
    {91,25,0},
    {92,93,58,0},
    {94,93,58,0},
    {95,96,75,67,0},
    {30,67,0},
};
static uint8_t frame[8][128], previous[8][128];

static void clear_frame(void)
{
    unsigned x,p;
    for(p=0;p<8;++p) for(x=0;x<128;++x) frame[p][x]=0;
}

static void flush(unsigned pages,int force)
{
    unsigned p,x,first,end;
    for(p=0;p<pages;++p) {
        first=0; end=128;
        if(!force) {
            while(first<128 && previous[p][first]==frame[p][first]) ++first;
            if(first==128) continue;
            while(end>first && previous[p][end-1]==frame[p][end-1]) --end;
        }
        page_start((uint8_t)p,(uint8_t)first);
        for(x=first;x<end;++x) {
            send(frame[p][x]);
            previous[p][x]=frame[p][x];
        }
        stop();
    }
}

static void label(unsigned index,unsigned x,unsigned row)
{
    unsigned i,j,v;
    for(i=0;labels[index][i];++i) {
        for(j=0;j<16;++j,++x) {
            v=cn[labels[index][i]-1][j];
            frame[2*row][x]=(uint8_t)v;
            frame[2*row+1][x]=(uint8_t)(v>>8);
        }
    }
}

static void ascii_text(unsigned x,unsigned y,const char *s,unsigned scale)
{
    unsigned k,i,j,a,b,py;
    while(*s && x+5*scale<=128) {
        for(k=0;keys[k] && keys[k]!=*s;++k) {}
        if(!keys[k]) k=0;
        for(i=0;i<5;++i) for(j=0;j<7;++j) {
            if(!(glyph[k][i] & (1U<<j))) continue;
            for(a=0;a<scale;++a) for(b=0;b<scale;++b) {
                py=y+j*scale+b;
                frame[py/8][x+i*scale+a]|=(uint8_t)(1U<<(py%8));
            }
        }
        x+=6*scale;
        ++s;
    }
}

void OLED_Menu(unsigned selected)
{
    unsigned i,p,x;
    clear_frame();
    label(0,32,0);
    for(i=0;i<3;++i) {
        label(1+i,32,i+1);
        if(i==selected) {
            for(p=2+i*2;p<4+i*2;++p)
                for(x=4;x<124;++x) frame[p][x]^=0xff;
        }
    }
    flush(8,1);
}

static void number(unsigned n,unsigned x,unsigned y,unsigned scale)
{
    char t[]="---";
    if(n) {
        t[0]=n>=100 ? (char)('0'+n/100) : ' ';
        t[1]=(char)('0'+n/10%10);
        t[2]=(char)('0'+n%10);
    }
    ascii_text(x,y,t,scale);
}

void OLED_Values(unsigned mode,unsigned hr,unsigned spo2,unsigned state,int force)
{
    unsigned x,p;
    clear_frame();
    label(14+mode,5,0);
    for(p=0;p<2;++p) for(x=1;x<41;++x) frame[p][x]^=0xff;
    if(state==51) {
        ascii_text(48,1,"K2",2);
        label(50,80,0);
    } else label(state,54,0);
    if(!mode) {
        label(4,5,1); label(5,5,2);
        number(hr,43,17,2); number(spo2,43,33,2);
        ascii_text(88,17,"BPM",2); ascii_text(88,33,"%",2);
    } else {
        number(mode==1?hr:spo2,8,18,4);
        ascii_text(86,28,mode==1?"BPM":"%",2);
    }
    flush(6,force);
}

/* History UI: labels 18..21 are the four main menu entries. */
static void highlight(unsigned row)
{
    unsigned x,p;
    for(p=2*row;p<2*row+2;++p)
        for(x=4;x<124;++x) frame[p][x]^=0xff;
}

static void decimal_at(uint32_t n,unsigned width,unsigned x,unsigned y,unsigned scale)
{
    char t[11];
    unsigned i=10;
    t[i]=0;
    do { t[--i]=(char)('0'+n%10); n/=10; } while(n || 10-i<width);
    ascii_text(x,y,t+i,scale);
}

void OLED_Root(unsigned choice)
{
    unsigned i;
    clear_frame();
    for(i=0;i<4;++i) label(18+i,32,i);
    highlight(choice);
    flush(8,1);
}

void OLED_History(unsigned index,unsigned count,uint32_t id,unsigned hr,unsigned sp)
{
    clear_frame();
    label(19,4,0);
    if(count) {
        decimal_at(index+1,3,78,4,1);
        ascii_text(97,4,":",1);
        decimal_at(count,3,105,4,1);
        label(23,4,1);
        decimal_at(id,3,44,id>999999U?20:17,id>999999U?1:2);
        label(4,4,2); number(hr,44,33,2); ascii_text(88,33,"BPM",2);
        label(5,4,3); number(sp,44,49,2); ascii_text(88,49,"%",2);
    } else {
        label(22,32,2);
        ascii_text(36,53,"K1",1); label(37,56,3);
    }
    flush(8,1);
}

void OLED_Confirm(unsigned yes)
{
    clear_frame();
    label(20,32,0);
    label(26,48,1); label(27,32,2);
    highlight(yes ? 2 : 1);
    label(28,16,3); ascii_text(52,49,"K3",2); label(29,80,3);
    flush(8,1);
}

void OLED_Info(unsigned count,int warning)
{
    clear_frame();
    label(21,32,0);
    ascii_text(31,20,"STM32F103C8",1);
    label(36,5,2); decimal_at(count,3,42,36,1);
    ascii_text(62,36,":100",1); label(25,94,2);
    if(warning) label(35,32,3);
    else {
        label(28,16,3); ascii_text(52,49,"K2",2); label(50,80,3);
    }
    flush(8,1);
}

void OLED_Notice(unsigned msg,uint32_t id,unsigned hr,unsigned sp)
{
    clear_frame();
    if(msg==30) {
        label(30,32,0); label(23,4,1);
        decimal_at(id,3,44,id>999999U?20:17,id>999999U?1:2);
        label(4,4,2); number(hr,44,33,2); ascii_text(88,33,"BPM",2);
        label(5,4,3); number(sp,44,49,2); ascii_text(88,49,"%",2);
    } else {
        label(msg,msg==33?40:32,1);
        if(msg==31) label(38,32,2);
    }
    flush(8,1);
}
