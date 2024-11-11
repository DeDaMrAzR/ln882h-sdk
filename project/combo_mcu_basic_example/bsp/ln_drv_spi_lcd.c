/**
 * @file     ln_drv_spi_lcd.c
 * @author   BSP Team 
 * @brief 
 * @version  0.0.0.1
 * @date     2023-11-09
 * 
 * @copyright Copyright (c) 2023 Shanghai Lightning Semiconductor Technology Co. Ltd
 * 
 */

#include "ln_drv_spi_lcd.h"

#define LN_SPI_LCD_CS_LOW               hal_gpio_pin_reset(SPI_LCD_CS_PORT,SPI_LCD_CS_PIN)
#define LN_SPI_LCD_CS_HIGH              hal_gpio_pin_set(SPI_LCD_CS_PORT,SPI_LCD_CS_PIN)

#define LN_SPI_LCD_DC_LOW               hal_gpio_pin_reset(SPI_LCD_DC_PORT,SPI_LCD_DC_PIN)
#define LN_SPI_LCD_DC_HIGH              hal_gpio_pin_set(SPI_LCD_DC_PORT,SPI_LCD_DC_PIN)

#define LN_SPI_LCD_RST_LOW              hal_gpio_pin_reset(SPI_LCD_RES_PORT,SPI_LCD_RES_PIN)
#define LN_SPI_LCD_RST_HIGH             hal_gpio_pin_set(SPI_LCD_RES_PORT,SPI_LCD_RES_PIN)

void ln_spi_lcd_hw_init(void)
{
    /*SPI INIT*/

    /* 1. 配置引脚*/
    hal_gpio_pin_afio_select(SPI_LCD_SCL_PORT,SPI_LCD_SCL_PIN,SPI0_CLK);
    hal_gpio_pin_afio_select(SPI_LCD_SDA_PORT,SPI_LCD_SDA_PIN,SPI0_MOSI);
    hal_gpio_pin_afio_en(SPI_LCD_SCL_PORT,SPI_LCD_SCL_PIN,HAL_ENABLE);
    hal_gpio_pin_afio_en(SPI_LCD_SDA_PORT,SPI_LCD_SDA_PIN,HAL_ENABLE);
    
    //配置CS引脚
    gpio_init_t_def gpio_init;
    memset(&gpio_init,0,sizeof(gpio_init));
    gpio_init.dir = GPIO_OUTPUT;
    gpio_init.pin = SPI_LCD_CS_PIN;
    gpio_init.speed = GPIO_HIGH_SPEED;
    hal_gpio_init(SPI_LCD_CS_PORT,&gpio_init);
    hal_gpio_pin_set(SPI_LCD_CS_PORT,SPI_LCD_CS_PIN);

    //配置DC引脚
    gpio_init.pin = SPI_LCD_DC_PIN;
    hal_gpio_init(SPI_LCD_DC_PORT,&gpio_init);
    hal_gpio_pin_set(SPI_LCD_DC_PORT,SPI_LCD_DC_PIN);

    //配置RST引脚
    gpio_init.pin = SPI_LCD_RES_PIN;
    hal_gpio_init(SPI_LCD_RES_PORT,&gpio_init);
    hal_gpio_pin_set(SPI_LCD_RES_PORT,SPI_LCD_RES_PIN);

    /* 2. 配置SPI */
    spi_init_type_def spi_init;
    memset(&spi_init,0,sizeof(spi_init));

    spi_init.spi_baud_rate_prescaler = SPI_BAUDRATEPRESCALER_2;         //设置波特率
    spi_init.spi_mode      = SPI_MODE_MASTER;                           //设置主从模式
    spi_init.spi_data_size = SPI_DATASIZE_8B;                           //设置数据大小
    spi_init.spi_first_bit = SPI_FIRST_BIT_MSB;                         //设置帧格式
    spi_init.spi_cpol      = SPI_CPOL_LOW;                              //设置时钟极性
    spi_init.spi_cpha      = SPI_CPHA_1EDGE;                            //设置时钟相位
    hal_spi_init(SPI0_BASE,&spi_init);                                  //初始化SPI
    hal_spi_en(SPI0_BASE,HAL_ENABLE);                                   //SPI使能
    hal_spi_ssoe_en(SPI0_BASE,HAL_DISABLE);                             //关闭CS OUTPUT
    
    /* init the spi tx dma */
    dma_init_t_def dma_init;
    memset(&dma_init,0,sizeof(dma_init));
    
    dma_init.dma_mem_addr = (uint32_t)0;                                //设置DMA内存地址
    dma_init.dma_data_num = 0;                                          //设置DMA传输次数
    dma_init.dma_dir = DMA_READ_FORM_MEM;                               //设置DMA方向
    dma_init.dma_mem_inc_en = DMA_MEM_INC_EN;                           //设置DMA内存是否增长
    dma_init.dma_p_addr = SPI0_DATA_REG;                                //设置DMA外设地址
    dma_init.dma_p_size = DMA_P_SIZE_16_BIT;
    dma_init.dma_mem_size = DMA_MEM_SIZE_16_BIT;
    hal_dma_init(DMA_CH_4,&dma_init);                                   //初始化DMA
    hal_dma_en(DMA_CH_4,HAL_DISABLE);                                   //DMA使能
    hal_spi_dma_en(SPI0_BASE,SPI_DMA_TX_EN,HAL_DISABLE);                //SPI DMA TX 使能
}

static void ln_spi_lcd_write_u8_data(uint8_t data) 
{	
    LN_SPI_LCD_CS_LOW;
    hal_spi_wait_bus_idle(SPI0_BASE,1000000);   
    if(hal_spi_wait_txe(SPI0_BASE,1000000) == 1)
        hal_spi_send_data(SPI0_BASE,data);
    hal_spi_wait_bus_idle(SPI0_BASE,1000000);   
    LN_SPI_LCD_CS_HIGH;
}

static void ln_spi_lcd_write_u16_data(uint16_t data) 
{
    ln_spi_lcd_write_u8_data(data >> 8);
    ln_spi_lcd_write_u8_data(data);
}

static void ln_spi_lcd_write_cmd(uint8_t cmd)
{
    LN_SPI_LCD_DC_LOW;
    ln_spi_lcd_write_u8_data(cmd);
    LN_SPI_LCD_DC_HIGH;
}

/**
 * @brief 设置起始和结束地址
 *        x1,x2 设置列的起始和结束地址
 *        y1,y2 设置行的起始和结束地址
 */
static void ln_spi_lcd_set_addr(uint16_t x1, uint16_t y1, uint16_t x2, uint16_t y2)
{
    ln_spi_lcd_write_cmd(0x2a);    //列地址设置
    ln_spi_lcd_write_u16_data(x1);
    ln_spi_lcd_write_u16_data(x2);
    ln_spi_lcd_write_cmd(0x2b);    //行地址设置
    ln_spi_lcd_write_u16_data(y1);
    ln_spi_lcd_write_u16_data(y2);
    ln_spi_lcd_write_cmd(0x2c);    //储存器写
}


int ln_drv_spi_lcd_init(void)
{
	ln_spi_lcd_hw_init(); //初始化GPIO
	
	LN_SPI_LCD_RST_LOW;    //复位
	OS_MsDelay(100);
	LN_SPI_LCD_RST_HIGH;
	OS_MsDelay(100);
	
	//************* Start Initial Sequence **********//
	ln_spi_lcd_write_cmd(0x11);    //Sleep out 
	OS_MsDelay(120);               //Delay 120ms 
	//************* Start Initial Sequence **********// 
    //------------------------------display and color format setting--------------------------------//
//240*240 LCD ST7789
//	ln_spi_lcd_write_cmd(0xB2);     
//	ln_spi_lcd_write_u8_data(0x0C);   
//	ln_spi_lcd_write_u8_data(0x0C);   
//	ln_spi_lcd_write_u8_data(0x00);   
//	ln_spi_lcd_write_u8_data(0x33);   
//	ln_spi_lcd_write_u8_data(0x33);   

//	ln_spi_lcd_write_cmd(0x35);     
//	ln_spi_lcd_write_u8_data(0x00);   

//	ln_spi_lcd_write_cmd(0x36);     
//	if(USE_HORIZONTAL==0)ln_spi_lcd_write_u8_data(0x00);
//	else if(USE_HORIZONTAL==1)ln_spi_lcd_write_u8_data(0xC0);
//	else if(USE_HORIZONTAL==2)ln_spi_lcd_write_u8_data(0x70);
//	else ln_spi_lcd_write_u8_data(0xA0);  

//	ln_spi_lcd_write_cmd(0x3A);     
//	ln_spi_lcd_write_u8_data(0x05);   

//	ln_spi_lcd_write_cmd(0xB7);     
//	ln_spi_lcd_write_u8_data(0x35);   

//	ln_spi_lcd_write_cmd(0xBB);     
//	ln_spi_lcd_write_u8_data(0x2D);   

//	ln_spi_lcd_write_cmd(0xC0);     
//	ln_spi_lcd_write_u8_data(0x2C);   

//	ln_spi_lcd_write_cmd(0xC2);     
//	ln_spi_lcd_write_u8_data(0x01);   

//	ln_spi_lcd_write_cmd(0xC3);     
//	ln_spi_lcd_write_u8_data(0x15);   

//	ln_spi_lcd_write_cmd(0xC4);     
//	ln_spi_lcd_write_u8_data(0x20);   

//	ln_spi_lcd_write_cmd(0xC6);     
//	ln_spi_lcd_write_u8_data(0x0F);   

//	ln_spi_lcd_write_cmd(0xD0);     
//	ln_spi_lcd_write_u8_data(0xA4);   
//	ln_spi_lcd_write_u8_data(0xA1);   

//	ln_spi_lcd_write_cmd(0xD6);     
//	ln_spi_lcd_write_u8_data(0xA1);   

//	ln_spi_lcd_write_cmd(0xE0);     
//	ln_spi_lcd_write_u8_data(0x70);   
//	ln_spi_lcd_write_u8_data(0x05);   
//	ln_spi_lcd_write_u8_data(0x0A);   
//	ln_spi_lcd_write_u8_data(0x0B);   
//	ln_spi_lcd_write_u8_data(0x0A);   
//	ln_spi_lcd_write_u8_data(0x27);   
//	ln_spi_lcd_write_u8_data(0x2F);   
//	ln_spi_lcd_write_u8_data(0x44);   
//	ln_spi_lcd_write_u8_data(0x47);   
//	ln_spi_lcd_write_u8_data(0x37);   
//	ln_spi_lcd_write_u8_data(0x14);   
//	ln_spi_lcd_write_u8_data(0x14);   
//	ln_spi_lcd_write_u8_data(0x29);   
//	ln_spi_lcd_write_u8_data(0x2F);   

//	ln_spi_lcd_write_cmd(0xE1);     
//	ln_spi_lcd_write_u8_data(0x70);   
//	ln_spi_lcd_write_u8_data(0x07);   
//	ln_spi_lcd_write_u8_data(0x0C);   
//	ln_spi_lcd_write_u8_data(0x08);   
//	ln_spi_lcd_write_u8_data(0x08);   
//	ln_spi_lcd_write_u8_data(0x04);   
//	ln_spi_lcd_write_u8_data(0x2F);   
//	ln_spi_lcd_write_u8_data(0x33);   
//	ln_spi_lcd_write_u8_data(0x46);   
//	ln_spi_lcd_write_u8_data(0x18);   
//	ln_spi_lcd_write_u8_data(0x15);   
//	ln_spi_lcd_write_u8_data(0x15);   
//	ln_spi_lcd_write_u8_data(0x2B);   
//	ln_spi_lcd_write_u8_data(0x2D);   
//	ln_spi_lcd_write_cmd(0x21);     
//	ln_spi_lcd_write_cmd(0x29);     
//	ln_spi_lcd_write_cmd(0x2C);    


//  2.8 320*240 ST7789V
//    ln_spi_lcd_write_cmd( 0x11);     

//	OS_MsDelay(120);                //ms      

//	ln_spi_lcd_write_cmd( 0x36);
//	ln_spi_lcd_write_u8_data( 0x00);
//    
//	ln_spi_lcd_write_cmd(0x36);     
//	if(USE_HORIZONTAL==0)ln_spi_lcd_write_u8_data(0x00);
//	else if(USE_HORIZONTAL==1)ln_spi_lcd_write_u8_data(0xC0);
//	else if(USE_HORIZONTAL==2)ln_spi_lcd_write_u8_data(0x70);
//	else ln_spi_lcd_write_u8_data(0xA0);  

//	ln_spi_lcd_write_cmd( 0x3a);
//	ln_spi_lcd_write_u8_data( 0x55);			
//	//--------------------------------ST7789V Frame rate setting----------------------------------//
//	ln_spi_lcd_write_cmd( 0xb0);
//	ln_spi_lcd_write_u8_data( 0x11);
//	ln_spi_lcd_write_u8_data( 0xf0);
//	ln_spi_lcd_write_cmd( 0xb1);
//	ln_spi_lcd_write_u8_data( 0x40);
//	ln_spi_lcd_write_u8_data( 0x10);
//	ln_spi_lcd_write_u8_data( 0x12);

//	ln_spi_lcd_write_cmd( 0xb2);
//	ln_spi_lcd_write_u8_data( 0x0c);
//	ln_spi_lcd_write_u8_data( 0x0c);
//	ln_spi_lcd_write_u8_data( 0x00);
//	ln_spi_lcd_write_u8_data( 0x33);
//	ln_spi_lcd_write_u8_data( 0x33);

//	ln_spi_lcd_write_cmd( 0xb7);
//	ln_spi_lcd_write_u8_data( 0x75);//VGH=14.97  VGL=-10.43 //35

//	ln_spi_lcd_write_cmd( 0xbb);
//	ln_spi_lcd_write_u8_data( 0x19); 

//	ln_spi_lcd_write_cmd( 0xc0);
//	ln_spi_lcd_write_u8_data( 0x2c);

//	ln_spi_lcd_write_cmd( 0xc2);
//	ln_spi_lcd_write_u8_data( 0x01);

//	ln_spi_lcd_write_cmd( 0xc3);
//	ln_spi_lcd_write_u8_data( 0x0b);//10

//	ln_spi_lcd_write_cmd( 0xc4);
//	ln_spi_lcd_write_u8_data( 0x20);

//	ln_spi_lcd_write_cmd( 0xc6);
//	ln_spi_lcd_write_u8_data( 0x0f);

//	ln_spi_lcd_write_cmd( 0xd0);
//	ln_spi_lcd_write_u8_data( 0xa4);
//	ln_spi_lcd_write_u8_data( 0xa1);

//	ln_spi_lcd_write_cmd( 0xb0);
//	ln_spi_lcd_write_u8_data( 0x00);
//	ln_spi_lcd_write_u8_data( 0xd0);

//	ln_spi_lcd_write_cmd( 0xE0);
//	ln_spi_lcd_write_u8_data( 0x70);
//	ln_spi_lcd_write_u8_data( 0x04);
//	ln_spi_lcd_write_u8_data( 0x0C);
//	ln_spi_lcd_write_u8_data( 0x0E);
//	ln_spi_lcd_write_u8_data( 0x0E);
//	ln_spi_lcd_write_u8_data( 0x07);
//	ln_spi_lcd_write_u8_data( 0x32);
//	ln_spi_lcd_write_u8_data( 0x44);
//	ln_spi_lcd_write_u8_data( 0x44);
//	ln_spi_lcd_write_u8_data( 0x07);
//	ln_spi_lcd_write_u8_data( 0x10);
//	ln_spi_lcd_write_u8_data( 0x0E);
//	ln_spi_lcd_write_u8_data( 0x12);
//	ln_spi_lcd_write_u8_data( 0x16);

//	ln_spi_lcd_write_cmd( 0xE1);
//	ln_spi_lcd_write_u8_data( 0x70);
//	ln_spi_lcd_write_u8_data( 0x03);
//	ln_spi_lcd_write_u8_data( 0x0A);
//	ln_spi_lcd_write_u8_data( 0x0D);
//	ln_spi_lcd_write_u8_data( 0x0D);
//	ln_spi_lcd_write_u8_data( 0x1A);
//	ln_spi_lcd_write_u8_data( 0x33);
//	ln_spi_lcd_write_u8_data( 0x44);
//	ln_spi_lcd_write_u8_data( 0x44);
//	ln_spi_lcd_write_u8_data( 0x3F);
//	ln_spi_lcd_write_u8_data( 0x1C);
//	ln_spi_lcd_write_u8_data( 0x1B);
//	ln_spi_lcd_write_u8_data( 0x1D);
//	ln_spi_lcd_write_u8_data( 0x21);

//	ln_spi_lcd_write_cmd( 0x35);
//	ln_spi_lcd_write_u8_data( 0x00);

//	ln_spi_lcd_write_cmd( 0x29);



//  4.0 480*320 LCD ST7796
	ln_spi_lcd_write_cmd(0Xf0);
	ln_spi_lcd_write_u8_data(0xc3);
	ln_spi_lcd_write_cmd(0Xf0);
	ln_spi_lcd_write_u8_data(0x96);
	ln_spi_lcd_write_cmd(0x36);    // Memory Access Control 
	if(USE_HORIZONTAL==0)ln_spi_lcd_write_u8_data(0x48);
	else if(USE_HORIZONTAL==1)ln_spi_lcd_write_u8_data(0x88);
	else if(USE_HORIZONTAL==2)ln_spi_lcd_write_u8_data(0x28);
	else ln_spi_lcd_write_u8_data(0xE8);
	ln_spi_lcd_write_cmd(0X3a);
	ln_spi_lcd_write_u8_data(0x05);
	ln_spi_lcd_write_cmd(0Xe6);
	ln_spi_lcd_write_u8_data(0x0f);
	ln_spi_lcd_write_u8_data(0xf2);
	ln_spi_lcd_write_u8_data(0x3f);
	ln_spi_lcd_write_u8_data(0x4f);
	ln_spi_lcd_write_u8_data(0x4f);
	ln_spi_lcd_write_u8_data(0x28);
	ln_spi_lcd_write_u8_data(0x0e);
	ln_spi_lcd_write_u8_data(0x00);
	ln_spi_lcd_write_cmd(0Xc5);
	ln_spi_lcd_write_u8_data(0x2a);
	ln_spi_lcd_write_cmd(0Xe0);
	ln_spi_lcd_write_u8_data(0xf0);
	ln_spi_lcd_write_u8_data(0x03);
	ln_spi_lcd_write_u8_data(0x0a);
	ln_spi_lcd_write_u8_data(0x11);
	ln_spi_lcd_write_u8_data(0x14);
	ln_spi_lcd_write_u8_data(0x1c);
	ln_spi_lcd_write_u8_data(0x3b);
	ln_spi_lcd_write_u8_data(0x55);
	ln_spi_lcd_write_u8_data(0x4a);
	ln_spi_lcd_write_u8_data(0x0a);
	ln_spi_lcd_write_u8_data(0x13);
	ln_spi_lcd_write_u8_data(0x14);
	ln_spi_lcd_write_u8_data(0x1c);
	ln_spi_lcd_write_u8_data(0x1f);
	ln_spi_lcd_write_cmd(0Xe1);
	ln_spi_lcd_write_u8_data(0xf0);
	ln_spi_lcd_write_u8_data(0x03);
	ln_spi_lcd_write_u8_data(0x0a);
	ln_spi_lcd_write_u8_data(0x0c);
	ln_spi_lcd_write_u8_data(0x0c);
	ln_spi_lcd_write_u8_data(0x09);
	ln_spi_lcd_write_u8_data(0x36);
	ln_spi_lcd_write_u8_data(0x54);
	ln_spi_lcd_write_u8_data(0x49);
	ln_spi_lcd_write_u8_data(0x0f);
	ln_spi_lcd_write_u8_data(0x1b);
	ln_spi_lcd_write_u8_data(0x18);
	ln_spi_lcd_write_u8_data(0x1b);
	ln_spi_lcd_write_u8_data(0x1f);
	ln_spi_lcd_write_cmd(0Xf0);
	ln_spi_lcd_write_u8_data(0x3c);
	ln_spi_lcd_write_cmd(0Xf0);
	ln_spi_lcd_write_u8_data(0x69);
	ln_spi_lcd_write_cmd(0X29);
}

void ln_drv_spi_lcd_fill(uint16_t x1,uint16_t y1,uint16_t x2,uint16_t y2,uint16_t *color)
{
    hal_dma_en(DMA_CH_4, HAL_DISABLE);
    LN_SPI_LCD_CS_HIGH;
    hal_spi_dma_en(SPI0_BASE, SPI_DMA_TX_EN, HAL_DISABLE);
    
    hal_spi_set_data_size(SPI0_BASE, SPI_DATASIZE_8B);
    ln_spi_lcd_set_addr(x1, y1, x2, y2);
    hal_spi_set_data_size(SPI0_BASE, SPI_DATASIZE_16B);


    if ((x2 - x1 + 1) * (y2 - y1 + 1) > 65535)
    {
        LN_SPI_LCD_CS_LOW;
        hal_dma_set_mem_addr(DMA_CH_4, (uint32_t)color);
        hal_dma_set_data_num(DMA_CH_4, 65535);
        hal_spi_dma_en(SPI0_BASE, SPI_DMA_TX_EN, HAL_ENABLE);
        hal_dma_en(DMA_CH_4, HAL_ENABLE);
        while (hal_dma_get_data_num(DMA_CH_4) != 0);
        hal_spi_wait_bus_idle(SPI0_BASE, 10000);
        LN_SPI_LCD_CS_HIGH;
        
        hal_dma_en(DMA_CH_4, HAL_DISABLE);
        LN_SPI_LCD_CS_LOW;
        hal_dma_set_mem_addr(DMA_CH_4, (uint32_t)(color + 65535));
        hal_dma_set_data_num(DMA_CH_4, (x2 - x1 + 1) * (y2 - y1 + 1) - 65535);
        hal_spi_dma_en(SPI0_BASE, SPI_DMA_TX_EN, HAL_ENABLE);
        hal_dma_en(DMA_CH_4, HAL_ENABLE);
        while (hal_dma_get_data_num(DMA_CH_4) != 0);
        hal_spi_wait_bus_idle(SPI0_BASE, 10000);
        LN_SPI_LCD_CS_HIGH;
        hal_dma_en(DMA_CH_4, HAL_DISABLE);
    }
    else
    {
        LN_SPI_LCD_CS_LOW;
        hal_dma_set_mem_addr(DMA_CH_4, (uint32_t)color);
        hal_dma_set_data_num(DMA_CH_4, (x2 - x1 + 1) * (y2 - y1 + 1));
        hal_dma_set_mem_inc_en(DMA_CH_4, DMA_MEM_INC_EN);
        hal_spi_dma_en(SPI0_BASE, SPI_DMA_TX_EN, HAL_ENABLE);
        hal_dma_en(DMA_CH_4, HAL_ENABLE);
        while (hal_dma_get_data_num(DMA_CH_4) != 0){OS_MsDelay(1);};
        LN_SPI_LCD_CS_HIGH;
    }
}

