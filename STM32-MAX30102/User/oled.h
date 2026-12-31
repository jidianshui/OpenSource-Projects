#ifndef OLED_H
#define OLED_H
#include <stdint.h>
void Delay_us(uint32_t us);
void OLED_Init(void);
void OLED_Line(uint8_t row, const char *text);
void OLED_Wave(const int32_t *wave, unsigned start);
void OLED_Menu(unsigned selected);
void OLED_Values(unsigned mode,unsigned hr,unsigned spo2,unsigned state,int force);
void OLED_Root(unsigned choice);
void OLED_History(unsigned index,unsigned count,uint32_t id,unsigned hr,unsigned sp);
void OLED_Confirm(unsigned yes);
void OLED_Info(unsigned count,int warning);
void OLED_Notice(unsigned msg,uint32_t id,unsigned hr,unsigned sp);
#endif
