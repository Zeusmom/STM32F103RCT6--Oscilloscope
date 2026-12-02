#ifndef TASK_KEY_TASK_H_
#define TASK_KEY_TASK_H_


void KeyTask(void *pvParameters);

/* 创建按键扫描任务，在启动调度器前调用 */
void KeyTask_Start(void);

#endif /* TASK_KEY_TASK_H_ */
