#ifndef DMM_ACQ_H_
#define DMM_ACQ_H_

#include "Dmm/dmm_task.h"

/* 启动采集任务（调度器启动前调用，依赖 DmmTask_Start 已创建邮箱） */
void DmmAcq_Start(void);

/* 当前生效的量程 */
dmm_range_t DmmAcq_CurrentRange(void);

/* 直接读拨码开关当前对应的量程（不经过去抖，调试用） */
dmm_range_t DmmAcq_ReadHardware(void);

/* 最近一次由 VREFINT 反算出的 VDDA（mV），调试用 */
int32_t DmmAcq_GetVddaMv(void);

#endif /* DMM_ACQ_H_ */
