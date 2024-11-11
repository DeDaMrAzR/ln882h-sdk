/**
 * @file     ln_drv_spi_lcd.h
 * @author   BSP Team 
 * @brief 
 * @version  0.0.0.1
 * @date     2023-11-09
 * 
 * @copyright Copyright (c) 2023 Shanghai Lightning Semiconductor Technology Co. Ltd
 * 
 */

#ifndef __LN_DRV_SPI_LCD_H__
#define __LN_DRV_SPI_LCD_H__

#ifdef __cplusplus
extern "C" {
#endif

#include "hal/hal_spi.h"
#include "hal/hal_dma.h"
#include "hal/hal_gpio.h"

#include "osal/osal.h"

#define SPI_LCD_SCL_PORT    GPIOA_BASE
#define SPI_LCD_SCL_PIN     GPIO_PIN_5
#define SPI_LCD_SDA_PORT    GPIOA_BASE
#define SPI_LCD_SDA_PIN     GPIO_PIN_6
#define SPI_LCD_DC_PORT     GPIOA_BASE
#define SPI_LCD_DC_PIN      GPIO_PIN_10
#define SPI_LCD_RES_PORT    GPIOA_BASE
#define SPI_LCD_RES_PIN     GPIO_PIN_7
#define SPI_LCD_CS_PORT     GPIOA_BASE
#define SPI_LCD_CS_PIN      GPIO_PIN_11


#define USE_HORIZONTAL 2  //设置横屏或者竖屏显示 0或1为竖屏 2或3为横屏

#define LCD_W 480
#define LCD_H 320


/* R     G      B      */
/* 00000 000000 00000  */
#define WHITE         	 0xFFFF
#define BLACK         	 0x0000	  
#define BLUE           	 0x001F  
#define BRED             0XF81F
#define GRED 			 0XFFE0
#define GBLUE			 0X07FF
#define RED           	 0xF800
#define MAGENTA       	 0xF81F
#define GREEN         	 0x07E0
#define CYAN          	 0x7FFF
#define YELLOW        	 0xFFE0
#define BROWN 			 0XBC40 
#define BRRED 			 0XFC07
#define GRAY  			 0X8430 
#define DARKBLUE      	 0X01CF
#define LIGHTBLUE      	 0X7D7C	
#define GRAYBLUE       	 0X5458 
#define LIGHTGREEN     	 0X841F 
#define LGRAY 			 0XC618 
#define LGRAYBLUE        0XA651 
#define LBBLUE           0X2B12 

int ln_drv_spi_lcd_init(void);
void ln_drv_spi_lcd_fill(uint16_t x1,uint16_t y1,uint16_t x2,uint16_t y2,uint16_t *color);
#ifdef __cplusplus
}
#endif

#endif /* __LN_DRV_SPI_LCD_H__ */
