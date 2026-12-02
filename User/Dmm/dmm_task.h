#ifndef DMM_TASK_H_
#define DMM_TASK_H_

#include <stdint.h>
#include "FreeRTOS.h"
#include "queue.h"

/* 量程顺序与硬件真值表一致：低电平全关 = 1k 档 */
typedef enum
{
  DMM_RANGE_50V = 0,
  DMM_RANGE_10V,
  DMM_RANGE_2V,
  DMM_RANGE_1K,
  DMM_RANGE_10K,
  DMM_RANGE_100K,
  DMM_RANGE_1M,
  DMM_RANGE_NUM
} dmm_range_t;

/* 电阻档开路（超量程）哨兵值，界面显示 OL */
#define DMM_OHM_OVERFLOW   0x7FFFFFFF

/* 一次 DMM 测量结果，通过邮箱（长度 1 的队列 + 覆盖写）传递 */
typedef struct
{
  uint32_t seq;          /* 递增序号，用于判断是否为新数据 */
  int32_t  value;        /* 电压档：微伏；电阻档：欧姆 */
  int32_t  ps_mv;        /* 稳压电源输出电压（mV） */
  uint8_t  range_idx;    /* dmm_range_t */
  uint8_t  valid;        /* 0 = DMM 数据无效 */
  uint8_t  ps_valid;     /* 0 = 稳压电源数据无效 */
  uint8_t  reserved;
} dmm_msg_t;

/* 创建邮箱（调度器启动前调用一次） */
void DmmTask_Start(void);

/* 生产者：写入最新值，覆盖旧值，永不阻塞 */
BaseType_t Dmm_Post(const dmm_msg_t *msg);

/* 消费者：读取最新值但不取走（邮箱语义），timeout 不要给 portMAX_DELAY */
BaseType_t Dmm_Peek(dmm_msg_t *out, TickType_t timeout);

#endif /* DMM_TASK_H_ */
