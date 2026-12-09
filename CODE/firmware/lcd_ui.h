#ifndef LCD_UI_H
#define LCD_UI_H

#include <stdbool.h>
#include "sensors.h"

#ifdef __cplusplus
extern "C" {
#endif

void lcd_ui_init(void);
void lcd_ui_update(const sensor_reading_t *reading, const sys_config_t *cfg);

#ifdef __cplusplus
}
#endif

#endif /* LCD_UI_H */
