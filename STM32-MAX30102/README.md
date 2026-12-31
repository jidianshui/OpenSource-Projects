# STM32 心率血氧检测仪

**版本：V1.0（2026-12-31，首次归档）**

基于 STM32F103C8T6 和 MAX30102 裸芯片的自制 PCB，实现心率、血氧估算及实时 PPG 波形显示。支持 OLED 中文菜单、三种测量模式、手指检测、100 条历史记录查询及掉电保存。采用 Type-C 5V 供电。

## 工程结构

- `PPG_OLED.uvprojx`：Keil5 工程入口。
- `User/`：应用代码、OLED 驱动、中文字库、PPG 算法及 Flash 历史记录管理。
- `CMSIS/`、`SPL/`：本工程使用的芯片和标准外设库文件，保留原有版权说明。
- `DebugConfig/`、`PPG_OLED.uvoptx`：调试配置。
- `firmware/PPG_OLED.hex`：原工程最新编译生成的 HEX 文件。

## 编译和下载

1. 使用 Keil MDK 5（ARM Compiler 5.06）并安装 STM32F1 器件支持包。
2. 打开 `PPG_OLED.uvprojx`，编译工程。
3. 使用 ST-LINK 的 SWD 接口下载，BOOT0 默认置低；仅使用一路电源为板子供电，勿并联两个电源输出。
4. 上电后通过三个独立按键切换菜单及测量模式；稳定测量时长按 KEY2 保存，历史记录可查询和清除。

## 硬件接口

| 功能 | STM32 引脚 |
| --- | --- |
| MAX30102 I2C | PB6 / PB7（SCL / SDA） |
| OLED I2C | PB10 / PB11（SCL / SDA） |
| LED 电源使能 | PB8（低电平有效） |
| MAX30102 中断 | PB5（预留） |
| KEY1 / KEY2 / KEY3 | PA0 / PA1 / PA2 |
| SWD | PA13 / PA14（SWDIO / SWCLK） |
| UART | PA9 / PA10（预留） |

## 注意事项

- 内部 Flash 最后 4KB 用于历史记录，更新固件时避免整片擦除，否则会清除记录。
- V1.0 为已完成实物功能调试的工程归档，未经过医疗级校准，仅供电子设计学习及实验研究，不作为医疗诊断依据。
- 本项目的第三方库保留原有版权和许可条款。
