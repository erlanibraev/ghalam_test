/*
 * Task 5: Протоколы связи — I2C Master (STM32F4, SPL).
 *
 * Исправленная версия примера из Приложения 1 (см. Task5.md, README.md).
 * Внимание: код использует STM32F4 SPL и предназначен для сборки в составе
 * STM32-проекта (с stm32f4xx_*.h). Текущий CMake-проект под десктоп его
 * не соберёт — это ожидаемо, так как задание требует реализации под МК.
 */

#include "stm32f4xx.h"
#include "stm32f4xx_i2c.h"
#include "stm32f4xx_rcc.h"
#include "stm32f4xx_gpio.h"

#define I2C_SPEED           100000U   /* 100 kHz, Standard mode */

/* 0xA0 — это уже 8-битный адрес со сдвигом (7-bit = 0x50, EEPROM AT24Cxx).
 * I2C_Send8bitAddress() ожидает именно 8-битный вид (бит 0 — направление). */
#define I2C_SLAVE_ADDRESS   0xA0

/* FIX: добавлен таймаут для busy-wait ожиданий, чтобы код не «зависал»
 * при сбое шины (в исходнике циклы while(!...) были без выхода). */
#define I2C_TIMEOUT         100000U
#define I2C_WAIT(cond)      do {                                  \
                                uint32_t _to = I2C_TIMEOUT;       \
                                while ((cond) && _to--) { }       \
                                if (_to == 0U) return -1;         \
                            } while (0)

static I2C_InitTypeDef I2C_InitStruct;

void I2C1_Init(void)
{
    GPIO_InitTypeDef GPIO_InitStruct;

    RCC_APB1PeriphClockCmd(RCC_APB1Periph_I2C1, ENABLE);
    RCC_AHB1PeriphClockCmd(RCC_AHB1Periph_GPIOB, ENABLE);

    GPIO_InitStruct.GPIO_Pin   = GPIO_Pin_6 | GPIO_Pin_7; /* SCL=PB6, SDA=PB7 */
    GPIO_InitStruct.GPIO_Mode  = GPIO_Mode_AF;
    GPIO_InitStruct.GPIO_Speed = GPIO_Speed_50MHz;
    GPIO_InitStruct.GPIO_OType = GPIO_OType_OD;
    /* FIX: было GPIO_PuPd_UP. На линиях I2C обязательны внешние pull-up,
     * внутренние подтяжки лучше отключать, чтобы не портить фронты. */
    GPIO_InitStruct.GPIO_PuPd  = GPIO_PuPd_NOPULL;
    GPIO_Init(GPIOB, &GPIO_InitStruct);

    GPIO_PinAFConfig(GPIOB, GPIO_PinSource6, GPIO_AF_I2C1);
    GPIO_PinAFConfig(GPIOB, GPIO_PinSource7, GPIO_AF_I2C1);

    I2C_DeInit(I2C1);
    I2C_InitStruct.I2C_ClockSpeed          = I2C_SPEED;
    I2C_InitStruct.I2C_Mode                = I2C_Mode_I2C;
    I2C_InitStruct.I2C_DutyCycle           = I2C_DutyCycle_2;
    I2C_InitStruct.I2C_OwnAddress1         = 0x00;
    I2C_InitStruct.I2C_Ack                 = I2C_Ack_Enable;
    /* FIX: было I2C_AcknowledgedAddress_8bit — несуществующий идентификатор.
     * Поле задаёт 7- или 10-битную адресацию собственного адреса. */
    I2C_InitStruct.I2C_AcknowledgedAddress = I2C_AcknowledgedAddress_7bit;
    I2C_Init(I2C1, &I2C_InitStruct);

    I2C_Cmd(I2C1, ENABLE);
}

/* FIX: в исходнике функция называлась I2C1_StartReception, но фактически
 * выполняла передачу (Direction_Transmitter, событие TRANSMITTER_MODE_SELECTED),
 * при этом ошибочно вызывала I2C_ReceiveData(I2C1, buffer[i]) — у функции
 * один аргумент, и она возвращает принятый байт. Здесь это корректная
 * передача мастером ведомому. */
int I2C1_WriteData(uint8_t slaveAddr, const uint8_t *buffer,
                   uint8_t length, uint8_t stopBit)
{
    I2C_WAIT(I2C_GetFlagStatus(I2C1, I2C_FLAG_BUSY));

    I2C_GenerateSTART(I2C1, ENABLE);
    I2C_WAIT(!I2C_CheckEvent(I2C1, I2C_EVENT_MASTER_MODE_SELECT));

    I2C_Send8bitAddress(I2C1, slaveAddr, I2C_Direction_Transmitter);
    I2C_WAIT(!I2C_CheckEvent(I2C1, I2C_EVENT_MASTER_TRANSMITTER_MODE_SELECTED));

    for (uint8_t i = 0; i < length; i++) {
        /* FIX: было I2C_ReceiveData(I2C1, buffer[i]) — неверный API. */
        I2C_SendData(I2C1, buffer[i]);
        I2C_WAIT(!I2C_CheckEvent(I2C1, I2C_EVENT_MASTER_BYTE_TRANSMITTED));
    }

    if (stopBit) {
        I2C_GenerateSTOP(I2C1, ENABLE);
    }
    return 0;
}

/* FIX: корректный приём мастером от ведомого с управлением NACK/STOP по
 * ST AN2824. В исходнике STOP ставился после цикла (приводил к лишнему
 * байту/ACK на последнем), а ACK отключался не в том месте. */
int I2C1_ReadData(uint8_t slaveAddr, uint8_t *buffer, uint8_t length)
{
    if (length == 0U) return 0;

    I2C_WAIT(I2C_GetFlagStatus(I2C1, I2C_FLAG_BUSY));

    I2C_AcknowledgeConfig(I2C1, ENABLE);
    I2C_GenerateSTART(I2C1, ENABLE);
    I2C_WAIT(!I2C_CheckEvent(I2C1, I2C_EVENT_MASTER_MODE_SELECT));

    /* FIX: было I2C_Direction_Transmitter и проверка TRANSMITTER_MODE_SELECTED. */
    I2C_Send8bitAddress(I2C1, slaveAddr, I2C_Direction_Receiver);
    I2C_WAIT(!I2C_CheckEvent(I2C1, I2C_EVENT_MASTER_RECEIVER_MODE_SELECTED));

    if (length == 1U) {
        /* FIX: для одного байта NACK и STOP формируются ДО чтения DR. */
        I2C_AcknowledgeConfig(I2C1, DISABLE);
        (void)I2C1->SR2;                         /* clear ADDR */
        I2C_GenerateSTOP(I2C1, ENABLE);
        I2C_WAIT(!I2C_GetFlagStatus(I2C1, I2C_FLAG_RXNE));
        buffer[0] = I2C_ReceiveData(I2C1);
    } else {
        for (uint8_t i = 0; i < length; i++) {
            if (i == (uint8_t)(length - 2U)) {
                /* FIX: NACK — перед чтением предпоследнего байта,
                 * STOP — до чтения последнего (AN2824). */
                I2C_WAIT(!I2C_CheckEvent(I2C1, I2C_EVENT_MASTER_BYTE_RECEIVED));
                I2C_AcknowledgeConfig(I2C1, DISABLE);
                I2C_GenerateSTOP(I2C1, ENABLE);
                buffer[i] = I2C_ReceiveData(I2C1);
            } else {
                I2C_WAIT(!I2C_CheckEvent(I2C1, I2C_EVENT_MASTER_BYTE_RECEIVED));
                buffer[i] = I2C_ReceiveData(I2C1);
            }
        }
    }

    I2C_AcknowledgeConfig(I2C1, ENABLE);   /* восстановить ACK на будущее */
    return 0;
}

int main(void)
{
    uint8_t data[2];

    I2C1_Init();

    /* FIX: в исходнике вызывалась несуществующая I2C1_StartTransmission().
     * Чтение из датчика — это приём (ReadData). */
    I2C1_ReadData(I2C_SLAVE_ADDRESS, data, 2);

    /* Запись в датчик — это передача (WriteData). */
    data[0] = 0x01;
    data[1] = 0x02;
    I2C1_WriteData(I2C_SLAVE_ADDRESS, data, 2, 1);

    while (1) { }
}
