#include "stm32f10x.h"
#include "oled.h"

/* U5 via U3. U7 uses its own bus on PB10/PB11.
 * PB8 is active low. PB5 is an input from U6, not needed for FIFO polling. */
#define SCL GPIO_Pin_6
#define SDA GPIO_Pin_7
#define LED_EN_N GPIO_Pin_8
#define MAX_ADDR 0x57U
#define RELEASE(p) (GPIOB->BSRR = (p))
#define LOW(p)     (GPIOB->BRR = (p))
#define HIGH(p)    ((GPIOB->IDR & (p)) != 0U)
#define TICK()     Delay_us(5)

static void board_init(void)
{
    GPIO_InitTypeDef io;
    RCC_APB2PeriphClockCmd(RCC_APB2Periph_GPIOB | RCC_APB2Periph_GPIOA, ENABLE);
    io.GPIO_Pin=GPIO_Pin_0 | GPIO_Pin_1 | GPIO_Pin_2; /* KEY1..3 */
    io.GPIO_Mode=GPIO_Mode_IPU;
    io.GPIO_Speed=GPIO_Speed_2MHz;
    GPIO_Init(GPIOA,&io);
    RELEASE(SCL | SDA | LED_EN_N);
    io.GPIO_Speed = GPIO_Speed_2MHz;
    io.GPIO_Mode = GPIO_Mode_Out_OD;
    io.GPIO_Pin = SCL | SDA | LED_EN_N;
    GPIO_Init(GPIOB, &io);
    io.GPIO_Pin = GPIO_Pin_5;
    io.GPIO_Mode = GPIO_Mode_IN_FLOATING;
    GPIO_Init(GPIOB, &io);
}

static int clock_high(void)
{
    unsigned n;
    RELEASE(SCL);
    for (n = 0; n < 100; ++n) {
        TICK();
        if (HIGH(SCL)) return 1;
    }
    return 0;
}

static int start_bus(void)
{
    RELEASE(SDA); TICK();
    if (!clock_high() || !HIGH(SDA)) return 0;
    LOW(SDA); TICK();
    LOW(SCL); TICK();
    return 1;
}

static int stop_bus(void)
{
    LOW(SCL); LOW(SDA); TICK();
    if (!clock_high()) { RELEASE(SDA); return 0; }
    RELEASE(SDA); TICK();
    return HIGH(SDA);
}

static int recover_bus(void)
{
    unsigned i;
    RELEASE(SDA); TICK();
    for (i = 0; i < 9 && !HIGH(SDA); ++i) {
        LOW(SCL); TICK();
        if (!clock_high()) return 0;
    }
    return stop_bus();
}

static int put_byte(uint8_t value)
{
    unsigned mask;
    int ack;
    for (mask = 128; mask; mask >>= 1) {
        if (value & mask) RELEASE(SDA);
        else LOW(SDA);
        TICK();
        if (!clock_high()) return 0;
        LOW(SCL); TICK();
    }
    RELEASE(SDA); TICK();
    if (!clock_high()) return 0;
    ack = !HIGH(SDA);
    LOW(SCL); TICK();
    return ack;
}

static int get_byte(uint8_t *out, int last)
{
    unsigned i, v = 0;
    RELEASE(SDA);
    for (i = 0; i < 8; ++i) {
        TICK();
        if (!clock_high()) return 0;
        v = (v << 1) | HIGH(SDA);
        LOW(SCL); TICK();
    }
    if (!last) LOW(SDA);
    TICK();
    if (!clock_high()) return 0;
    LOW(SCL); TICK();
    RELEASE(SDA);
    *out = (uint8_t)v;
    return 1;
}

static int select_reg(uint8_t reg)
{
    return start_bus() && put_byte(MAX_ADDR << 1) && put_byte(reg);
}

static int write_reg(uint8_t reg, uint8_t v)
{
    int ok = select_reg(reg) && put_byte(v);
    return stop_bus() && ok;
}

static int read_regs(uint8_t reg, uint8_t *data, unsigned count)
{
    int ok = select_reg(reg) && start_bus() && put_byte((MAX_ADDR << 1) | 1U);
    while (ok && count) {
        ok = get_byte(data++, count == 1);
        --count;
    }
    return stop_bus() && ok;
}

static int configure_sensor(void)
{
    /* Clear FIFO, average 4 samples, rollover, 100 Hz, 18 bits,
       4096 nA range, about 7 mA per LED. Start SpO2 mode last. */
    static const uint8_t config[][2] = {
        {0x04,0}, {0x05,0}, {0x06,0}, {0x08,0x50},
        {0x0A,0x27}, {0x0C,0x24}, {0x0D,0x24}, {0x09,0x03}
    };
    unsigned i;
    uint8_t mode;
    if (!write_reg(0x09, 0x40)) return 0;
    for (i = 0; i < 50; ++i) {
        Delay_us(2000);
        if (!read_regs(0x09, &mode, 1)) return 0;
        if (!(mode & 0x40)) break;
    }
    if (i == 50) return 0;
    for (i = 0; i < sizeof(config)/sizeof(config[0]); ++i)
        if (!write_reg(config[i][0],config[i][1])) return 0;
    return read_regs(0x09, &mode, 1) && (mode & 0xC7) == 3;
}

static uint32_t channel(const uint8_t *p)
{
    return ((uint32_t)(p[0] & 3U) << 16) | ((uint32_t)p[1] << 8) | p[2];
}

#include "ppg.h"
#include "history.h"

/* 10 ms TIM2 tick, HSI 8 MHz. Only queue events in interrupt context. */
enum { MENU_KEY=1, PREV_KEY, NEXT_KEY, DEBUG_ON, DEBUG_OFF, SAVE_KEY, LONG_OK };
enum { LIVE, ROOT, MODES, HISTORY, CONFIRM, INFO };
static volatile uint8_t events[16],head,tail;
static volatile uint32_t ticks;
static unsigned mode,menu,cursor,debug_view,root_item,history_index,yes;
static unsigned message,save_pending,avg_n,hr3[3],o23[3];
static uint32_t until_tick;

static void enqueue(uint8_t event)
{
    unsigned next=(head+1U)&15U;
    if(next!=tail) { events[head]=event; head=(uint8_t)next; }
}

void TIM2_IRQHandler(void)
{
    static uint8_t history[3],down[3],held[3];
    unsigned i,pressed,limit;
    TIM2->SR=0;
    ++ticks;
    pressed=~GPIOA->IDR;
    for(i=0;i<3;++i) {
        limit=i ? 200U : 60U;
        history[i]=(uint8_t)(((history[i]<<1)|((pressed>>i)&1U))&7U);
        if(history[i]==7 && !down[i]) {
            down[i]=1; held[i]=0;
        } else if(!history[i] && down[i]) {
            down[i]=0;
            if(held[i]<limit) enqueue((uint8_t)(i+1));
            else if(!i) enqueue(DEBUG_OFF);
        }
        if(down[i] && held[i]<limit && ++held[i]==limit)
            enqueue(i==0 ? DEBUG_ON : (i==1 ? SAVE_KEY : LONG_OK));
    }
}

static void keys_init(void)
{
    RCC->APB1ENR|=RCC_APB1ENR_TIM2EN;
    TIM2->PSC=7999;
    TIM2->ARR=9;
    TIM2->EGR=TIM_EGR_UG;
    TIM2->SR=0;
    TIM2->DIER=TIM_DIER_UIE;
    NVIC_EnableIRQ(TIM2_IRQn);
    TIM2->CR1=TIM_CR1_CEN;
}

static void notice(unsigned msg)
{
    message=msg;
    until_tick=ticks+180U;
}

/* Called once for each FIFO frame, with the estimate flag captured before
 * sample() slides the six-second window by one second. */
static void update_average(int new_estimate)
{
    if(!contact) {
        avg_n=0;
        return;
    }
    if(!new_estimate) return;
    if(!beats || !oxygen) { avg_n=0; return; }
    hr3[2]=hr3[1]; hr3[1]=hr3[0]; hr3[0]=beats;
    o23[2]=o23[1]; o23[1]=o23[0]; o23[0]=oxygen;
    if(avg_n<3) ++avg_n;
}

static void save_average(void)
{
    unsigned hr,sp;
    save_pending=0;
    if(!contact || avg_n<3 || !beats || !oxygen) { notice(31); return; }
    hr=(hr3[0]+hr3[1]+hr3[2]+1)/3;
    sp=(o23[0]+o23[1]+o23[2]+1)/3;
    /* A long press fires once. Require three new valid estimates for the
       next record, even when the finger stays on the sensor. */
    if(store_history(0,hr,sp)) { avg_n=0; notice(30); }
    else notice(32);
}

static int keys_update(void)
{
    int changed=0;
    if(message && (int32_t)(ticks-until_tick)>=0) { message=0; changed=1; }
    while(tail!=head) {
        unsigned key=events[tail];
        tail=(uint8_t)((tail+1U)&15U);
        changed=1;
        if(key==DEBUG_OFF) { debug_view=0; continue; }
        if(message || debug_view) continue;
        if(key==DEBUG_ON) { debug_view=1; continue; }
        if(key==MENU_KEY) {
            if(menu==LIVE) { menu=ROOT; root_item=0; }
            else if(menu==ROOT) menu=LIVE;
            else menu=ROOT;
        } else if(menu==LIVE) {
            if(key==SAVE_KEY) save_pending=1;
            else if(key==PREV_KEY || key==NEXT_KEY)
                mode=(mode+(key==PREV_KEY?2:1))%3;
        } else if(menu==ROOT) {
            if(key==PREV_KEY) root_item=(root_item+1)%4;
            if(key==NEXT_KEY) {
                menu=MODES+root_item;
                cursor=mode; history_index=0; yes=0;
            }
        } else if(menu==MODES) {
            if(key==PREV_KEY) cursor=(cursor+1)%3;
            if(key==NEXT_KEY) { mode=cursor; menu=LIVE; }
        } else if(menu==HISTORY && record_count) {
            if(key==PREV_KEY) history_index=(history_index+1)%record_count;
            if(key==NEXT_KEY || key==LONG_OK)
                history_index=(history_index+record_count-1)%record_count;
        } else if(menu==CONFIRM) {
            if(key==PREV_KEY) yes=!yes;
            else if(!yes && key==NEXT_KEY) menu=ROOT;
            else if(yes && key==LONG_OK) {
                int result=store_history(1,0,0);
                if(result) avg_n=0;
                yes=0; menu=ROOT; history_index=0;
                notice(result==1?33:(result==2?41:34));
            }
        }
    }
    return changed;
}

static void diagnostic_line(unsigned row,char *line,unsigned value,unsigned valid)
{
    int i;
    if(valid) {
        if(value>9999) value=9999;
        for(i=9;i>=6;--i) {
            line[i]=(char)('0'+value%10);
            value/=10;
        }
    }
    OLED_Line((uint8_t)row,line);
}

#include <string.h>
static unsigned state_label(const char *status)
{
    if(!strcmp(status,"NO FINGER")) return 6;
    if(!strcmp(status,"ADJUST")) return 7;
    if(!strcmp(status,"SAMPLING")) return 8;
    if(!strcmp(status,"TRACKING")) return 9;
    if(!strcmp(status,"WEAK IR") || !strcmp(status,"LOW PULSE")) return 10;
    if(!strcmp(status,"MOTION")) return 11;
    if(!strcmp(status,"SATURATED")) return 12;
    if(!strcmp(status,"HR RANGE") || !strcmp(status,"O2 RANGE")) return 17;
    return 13;
}

static void display(int force)
{
    static unsigned last_r,last_p,last_c,old_contact;
    static const char *old_status;
    char rline[]="RX1K: ----",pline[]="PER:  ----",cline[]="COR2: ----";
    const char *status;
    unsigned state;
    if(!debug_view && (message || menu)) {
        Reading *r=&records[history_index];
        if(!force) return;
        if(message) OLED_Notice(message,records[0].id,records[0].hr,records[0].o2);
        else if(menu==ROOT) OLED_Root(root_item);
        else if(menu==MODES) OLED_Menu(cursor);
        else if(menu==HISTORY) OLED_History(history_index,record_count,r->id,r->hr,r->o2);
        else if(menu==CONFIRM) OLED_Confirm(yes);
        else OLED_Info(record_count,storage_warning);
        return;
    }
    if (raw_ir>=260000 || raw_red>=260000) status="SATURATED";
    else if (!contact) status=raw_ir<10000 ? "NO FINGER" : "ADJUST";
    else if (!evaluated) status="SAMPLING";
    else status=quality;
    if(debug_view) {
        if(force || old_status!=status || last_r!=ratio_milli ||
           last_p!=periodicity || last_c!=coherence) {
            OLED_Line(0,status);
            diagnostic_line(1,rline,ratio_milli,ratio_milli!=0);
            diagnostic_line(2,pline,periodicity,periodicity!=0);
            diagnostic_line(3,cline,coherence,coherence!=0);
            last_r=ratio_milli; last_p=periodicity; last_c=coherence;
            old_status=status;
        }
        return;
    }
    state=(mode==1 && contact && beats) ? 9 : state_label(status);
    if(state==9 && avg_n==3) state=51; /* show KEY2 save hint */
    OLED_Values(mode,beats,oxygen,state,force);
    if(force || contact || old_contact!=contact) OLED_Wave(wave,wave_at);
    old_contact=contact;
}

static const char *measure(void)
{
    uint8_t id,ptr[3],data[6];
    unsigned pending,empty=0,refresh=0,prior;
    if (!recover_bus()) return "BUS LOW";
    if (!read_regs(0xFF,&id,1)) return "NO ACK";
    if (id!=0x15) return "ID ERROR";
    LOW(LED_EN_N);
    Delay_us(30000);
    if (!configure_sensor()) return "INIT ERROR";
    reset_window();
    contact=settle=avg_n=0;
    raw_ir=raw_red=0;
    keys_update();
    display(1);
    for (;;) {
        if(keys_update()) display(1);
        if (!read_regs(0x04,ptr,3)) return "I2C ERROR";
        if (ptr[1]) return "FIFO FULL";
        pending=((unsigned)ptr[0]-ptr[2]) & 31U;
        if (!pending) {
            if(save_pending) { save_average(); display(1); continue; }
            if (++empty>=100) return "NO DATA";
            Delay_us(10000);
            continue;
        }
        empty=0;
        prior=contact;
        do {
            if (!read_regs(0x07,data,6)) return "I2C ERROR";
            {
                int evaluate=(used==N_RAW-1);
                sample(channel(data),channel(data+3));
                update_average(evaluate);
            }
            ++refresh;
        } while (--pending);
        if (refresh>=5 || prior!=contact) {
            display(0);
            refresh=0;
        }
    }
}

int main(void)
{
    const char *error;
    uint32_t retry;
    board_init();
    OLED_Init();
    load_history();
    keys_init();
    for (;;) {
        OLED_Line(0,"MAX30102");
        error=measure();
        save_pending=avg_n=0;
        RELEASE(LED_EN_N);
        reset_window();
        contact=settle=0;
        raw_ir=raw_red=0;
        retry=ticks+120U;
        do {
            if(menu || message || debug_view) display(1);
            else {
                OLED_Line(0,error);
                OLED_Line(1,"HR:--- BPM");
                OLED_Line(2,"SPO2:---%");
                OLED_Wave(wave,0);
            }
            while(!keys_update() && (menu || message || debug_view ||
                  (int32_t)(ticks-retry)<0)) Delay_us(10000);
            if(save_pending) { save_pending=0; notice(31); }
        } while(menu || message || debug_view || (int32_t)(ticks-retry)<0);
    }
}

