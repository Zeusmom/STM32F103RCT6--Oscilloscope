#ifndef LCD_TASK_H_
#define LCD_TASK_H_


void LcdTask(void *pvParameters);

/* 创建 LCD 任务，在启动调度器前调用 */
void LcdTask_Start(void);

#endif /* LCD_TASK_H_ */
