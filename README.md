# STM32F103RCT6 三合一掌上仪器

基于 STM32F103RCT6 + FreeRTOS 的掌上仪器，集成 **示波器、万用表、信号发生器**，共用一路模拟前端与一块 320×240 彩屏。
硬件是铁头山羊的FreeRTOS的教学套件，学完之后写了一套新代码架构，仅作练习，精度不高供参考


- MCU：STM32F103RCT6（LQFP64，Cortex-M3 @72MHz）
- 系统：FreeRTOS（5 个任务，100Hz tick）
- 显示：320×240 TFT-LCD（行缓冲逐行推送，无整屏显存）
- 开发环境：STM32CubeMX + STM32CubeIDE（GNU Arm 工具链）

## 功能概览

### 示波器

| 项目 | 参数 |
|---|---|
| 垂直档位 | 10mV/div ~ 5V/div，9 档 |
| 时基 | 10µs/div ~ 5s/div，18 档，窗口 9 格 |
| 采样 | ADC1 规则组 CH1（PA1）+ TIM3 TRGO + DMA1_CH1，单帧最多 1024 点，最高 500ksps |
| 触发 | 外部比较器输出 PA3（EXTI3）上升沿，触发电平由 PA0 电位器调节 |
| 运行模式 | Auto / Normal / Single / Stop |
| 显示 | 1024 点按列压缩为 216 列 min/max 包络，保证高频信号不丢峰 |
| 读数 | Vpp、触发状态，画布内透明叠加 |

### 万用表

| 模式 | 档位 | 说明 |
|---|---|---|
| 直流电压 | 2V / 10V / 50V | 1MΩ 分压网络，抽头 1/1、1/5、1/25 |
| 电阻 | 1k / 10k / 100k / 1M | +2.5V 经参考电阻（200Ω/2k/20k/200k）激励被测电阻，测其两端电压 |

- 采样：ADC1 注入组，TIM2（10Hz）触发，一次转换 4 个 Rank（PS 电压、DMM、触发电平、VREFINT）
- 用 VREFINT 反算真实 VDDA，采样值按实测 VDDA 归一化
- 档位由拨码开关接入 GPIO 识别；换档后丢弃 3 帧等待前端建立

### 信号发生器（AWG）

| 波形 | 最高频率 |
|---|---|
| 正弦 Sin | 5kHz |
| 三角 Triangle | 10kHz |
| 方波 Square | 50kHz |
| 锯齿 Sawtooth | 10kHz |

- PA4（DAC_OUT1）+ TIM5 TRGO + DMA2_CH3 循环搬运波形表
- TIM5 计数时钟固定 1MHz，改频率只改 ARR
- 频率 1Hz ~ 50kHz 共 15 档；幅度由板上电位器调节
- 码值标定：`0 → -2V`、`1241 → 0V`、`2482 → +2V`

### 稳压电源显示

板载 Boost 电源（实测约 3.24V ~ 17.40V 可调）输出电压经 13:1 分压后采样，实时显示在底栏。

## 硬件资源分配

| 资源 | 用途 |
|---|---|
| ADC1 注入组 | JDR1=IN8(PB0) 电源电压，JDR2=IN9(PB1) 万用表前端，JDR3=IN0(PA0) 触发电平，JDR4=VREFINT |
| ADC1 规则组 + DMA1_CH1 | 示波器采样（CH1 / PA1） |
| TIM2 | 10Hz，触发 ADC1 注入组 |
| TIM3 | 示波器采样触发，ARR 随档位动态调整 |
| TIM5 | DAC 触发，动态 ARR 控制输出频率 |
| DAC + DMA2_CH3 | AWG 波形输出（PA4） |
| EXTI3（PA3） | 示波器外部触发输入 |
| PB12/PB13/PB14 | 电压档 50V / 10V / 2V 开关输入 |
| PB15/PC6/PC7 | 电阻档 10k / 100k / 1M 开关输入（全低为 1k） |
| SPI + GPIO | LCD（RS/NSS/SCK/MOSI/RST/BL） |
| PC8 | 蜂鸣器 |
| PC9/PA8/PC13/PC14/PC15/PC0 | 按键 |

### 模拟前端（万用表/电源共用）

```
信号 → R31 10k → BAV99 钳位(±2V) → 跟随器 → R32/R28 200k(1/2 分压 + 1V 偏置)
     → C15 100nF(16Hz 低通) → 缓冲 → PB1(ADC1_IN9)
V_adc = (V_signal + 2.0V) / 2   →   V_signal = 2 × (V_adc - V_bias)
```

示波器通道为 PA1（ADC1_IN1），前端同样为 0.5 增益 + 偏置结构。

## 目录结构

```
Oscilloscope/
├── Core/               CubeMX 生成：时钟、GPIO、外设初始化、中断
├── Drivers/            STM32 HAL + LCD、按键等驱动
├── FreeRTOS/           FreeRTOS 内核（配置在 Core/Inc/FreeRTOSConfig.h）
├── User/               应用层（User 为唯一顶层 include 根）
│   ├── Scope/          scope_acq（采样/压缩）+ scope_task
│   ├── Dmm/            dmm_acq（注入组采集与换算）+ dmm_task（邮箱）
│   ├── Awg/            awg（DAC + DMA 波形表）
│   ├── Ui/             key_task / lcd_task / buzzer_task
│   └── GUI/            gui、gui_ctrl、gui_scope、gui_dmm、gui_ps
├── Oscilloscope.ioc    CubeMX 工程
└── STM32F103RCTX_FLASH.ld
```

## 按键操作

| 按键 | 功能 |
|---|---|
| KEY1 | 焦点落到运行模式，再按循环切 Auto/Normal/Single/Stop |
| KEY2 | Scale 焦点在 X（时基）/ Y（垂直档位）之间切换 |
| KEY3 | 在 4 个游标（X1/X2/Y1/Y2）之间循环 |
| KEY4 | Generate 面板：波形 → 频率切换 |
| UP / DOWN | 增减当前焦点对应的值 |

## 编译与烧录

1. 用 STM32CubeIDE 导入本目录（`File → Open Projects from File System`）
2. 选择 **Debug** 配置，执行 `Project → Clean`，再 `Build`
3. 连接 ST-Link，`Run / Debug` 烧录

> 若用 CubeMX 重新生成代码，注意保留 `User/` 下用户代码；`.cproject` 的 include 路径为 `Core/Inc`、`Drivers/...`、`FreeRTOS/Inc`、`User`、`User/GUI`。

## 实现要点

- **任务划分**：`ScopeTask`、`DmmAcq`、`KeyTask`、`LcdTask`、`BuzzerTask` 各自独立；采集与显示通过邮箱/通知解耦，中断里只搬数据不做浮点。
- **示波器触发**：TIM3 自由运行，EXTI3 上升沿在中断里启动一次 DMA，保证帧首点贴近触发沿；处理完成后延迟 10ms 重新布防。
- **显示去重**：逐行比较行内容，内容不变不推 SPI；同时用整帧包络校验和检测波形整体变化（含水平移位），避免残影。
- **电阻档换算**：`Rx = Rref × V/(2.5V − V)`；由于 1MΩ 电压分压网络在欧姆档仍并在被测电阻两端，需再做一次并联还原 `Rx = R_meas × 1M/(1M − R_meas)`，否则 100k/1M 档会严重偏低。超量程显示 `OL`。

## 已知限制

- 1M 档测量小阻值（如 2k）时信号仅约 25mV，受前端偏置误差影响较大，建议换到更低档位。
- 电压档分压比与前端偏置为标称值，未做逐档校准；如需更高精度可调整 `dmm_acq.c` 中的档位参数。
- 电阻档参考电阻存在公差，读数精度约 ±5%。
