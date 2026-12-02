#ifndef BUZZER_TASK_H_
#define BUZZER_TASK_H_


void BuzzerTask(void *pvParameters);

/* 创建信号量与蜂鸣器任务，在启动调度器前调用 */
void BuzzerTask_Start(void);

/* 在按键回调中调用，释放二进制信号量触发一次鸣叫 */
void Buzzer_Notify(void);

#endif /* BUZZER_TASK_H_ */
