#include <stdint.h>
#include <stdbool.h>
#include <string.h>
#include <stdio.h>
#include <string.h>
#include "internal/mmio.h"
#include "peripheral/errc.h"
#include "peripheral/qspi.h"
#include "peripheral/gpio.h"

#define TEST_ADDR     0x7FF000UL       /* last 4 KB sector of the 8 MB chip */
#define MMAP_BASE     0x90000000UL    /* QUADSPI bank 1 memory-mapped window */
volatile int err_num = -1;
void read_jedec_id(uint8_t id[3], enum ti_errc_t *e) {
    qspi_cmd_t c = {0};
    c.instruction      = 0x9F;
    c.instruction_mode = QSPI_MODE_SINGLE;
    c.address_mode     = QSPI_MODE_NONE;
    c.address_size     = 0;
    c.address          = 0;
    c.dummy_cycles     = 0;
    c.data_mode        = QSPI_MODE_SINGLE;
    c.data_size        = 3;
    qspi_send_cmd(&c, id, true, e);
}
void exit_qpi(enum ti_errc_t *e) {
    qspi_cmd_t c = {0};
    c.instruction      = 0xF5;
    c.instruction_mode = QSPI_MODE_QUAD;
    c.address_mode     = QSPI_MODE_NONE;
    c.address_size     = 0;
    c.address          = 0;
    c.dummy_cycles     = 0;
    c.data_mode        = QSPI_MODE_NONE;
    c.data_size        = 0;
    qspi_send_cmd(&c, NULL, false, e);
}

void qspi_quad_write_read_test(enum ti_errc_t *e) {
    uint8_t wr[16]={0};
    uint8_t rd[16]={0};
    qspi_cmd_t c={0};

    for (int i = 0; i < (int)sizeof(wr); i++) wr[i] = (uint8_t)(i + 1);

    c.instruction      = 0x32;                 
    c.instruction_mode = QSPI_MODE_SINGLE;
    c.address_mode     = QSPI_MODE_SINGLE;
    c.address_size     = 3;
    c.address          = TEST_ADDR;
    c.dummy_cycles     = 0;
    c.data_mode        = QSPI_MODE_QUAD;
    c.data_size        = sizeof(wr);
    qspi_send_cmd(&c, wr, false, e);
    qspi_poll_status_blk();    

    asm("BKPT #0");

    c.instruction      = 0x6B;                 
    c.instruction_mode = QSPI_MODE_SINGLE;
    c.address_mode     = QSPI_MODE_SINGLE;
    c.address_size     = 3;
    c.address          = TEST_ADDR;
    c.dummy_cycles     = 8;
    c.data_mode        = QSPI_MODE_QUAD;
    c.data_size        = sizeof(rd);
    qspi_send_cmd(&c, rd, true, e);
    asm("BKPT #0");

    /* Check if read and write matches */
    for (uint32_t i = 0; i < 16; i++) {
        if (rd[i] != wr[i]) {
            asm("BKPT #0");
        }
    }
    
    return;
}
void dual_read(enum ti_errc_t *e){
    qspi_cmd_t c = {0};
    uint8_t rd[8]={0};

    c.instruction      = 0x3B;               // Dual Output Read command
    c.instruction_mode = QSPI_MODE_SINGLE;   // 1-line instruction (IO0)
    c.address_mode     = QSPI_MODE_SINGLE;   // 1-line address (IO0)
    c.address_size     = 0b10;               // 24-bit address (3 bytes -> ADSIZE = 2)
    c.address          = TEST_ADDR;               // e.g., 0x000000
    c.dummy_cycles     = 8;                  // Required 8 dummy clocks for 0x3B on S25FL064L
    c.data_mode        = QSPI_MODE_DUAL;     // 2-line data phase (IO0 + IO1)
    c.data_size        = sizeof(8);                // Number of bytes to read
    qspi_send_cmd(&c, rd, true, &e);
    asm("BKPT #0");

    return;
} 


void qspi_test(void) {
    enum ti_errc_t e;
    uint8_t id[3]={0};
    qspi_cmd_t c;

    /* 1. qspi_init */
    qspi_init();
    asm("BKPT #0");
   
    // exit_qpi(&e);
    
    /* 2. qspi_send_cmd: read JEDEC ID (expect 01 60 17) */
    read_jedec_id(id, &e);
    asm("BKPT #0");

    // /* 3. write enable, then check WEL bit in status register */
    send_wren_cmd(&e);

    uint8_t sr = 0;
    memset(&c, 0, sizeof(c));
    c.instruction      = 0x05;
    c.instruction_mode = QSPI_MODE_SINGLE;
    c.address_mode     = QSPI_MODE_NONE;
    c.data_mode        = QSPI_MODE_SINGLE;
    c.data_size        = 1;
    qspi_send_cmd(&c, &sr, true, &e);
    // if (!(sr & 0x02)) {
    //     while (1) { asm("BKPT #0"); }
    // }
    asm("BKPT #0") ;
    
    /* 4. qspi_send_cmd with address, no data: sector erase, then qspi_poll_status_blk */
    memset(&c, 0, sizeof(c));
    c.instruction      = 0x20;                 /* 4 KB sector erase */
    c.instruction_mode = QSPI_MODE_SINGLE;
    c.address_mode     = QSPI_MODE_SINGLE;
    c.address_size     = 0b10;                    /* 24-bit address */
    c.address          = TEST_ADDR;
    c.dummy_cycles     = 0;
    c.data_mode        = QSPI_MODE_NONE;
    c.data_size        = 0;
    qspi_send_cmd(&c, NULL, false, &e);
    qspi_poll_status_blk();                    /* hangs here if polling config is wrong */
    asm("BKPT #0");

    // /* 5. read back: sector should be 0xFF */
    uint8_t buf[64]={0};
    memset(&c, 0, sizeof(c));
    c.instruction      = 0x0B;                 /* fast read */
    c.instruction_mode = QSPI_MODE_SINGLE;
    c.address_mode     = QSPI_MODE_SINGLE;
    c.address_size     = 0b10;
    c.address          = TEST_ADDR;
    c.dummy_cycles     = 8;
    c.data_mode        = QSPI_MODE_SINGLE;
    c.data_size        = sizeof(buf);
    qspi_send_cmd(&c, buf, true, &e);
    // bool blank = true;
    // for (int i = 0; i < (int)sizeof(buf); i++) {
    //     if (buf[i] != 0xFF) blank = false;
    // }
    // if (!blank){while (1) { asm("BKPT #0"); }}
    asm("BKPT #0");

    /* 6. qspi_send_cmd write: page program 8 bytes */

    uint8_t wr[8]={0};
    for (int i = 0; i < (int)sizeof(wr); i++) wr[i] = (uint8_t)(i * 3 + 1);

    send_wren_cmd(&e);
    
    memset(&c, 0, sizeof(c));
    c.instruction      = 0x02;                 /* page program */
    c.instruction_mode = QSPI_MODE_SINGLE;
    c.address_mode     = QSPI_MODE_SINGLE;
    c.address_size     = 0b10;
    c.address          = TEST_ADDR;
    c.dummy_cycles     = 0;
    c.data_mode        = QSPI_MODE_SINGLE;
    c.data_size        = sizeof(wr);
    asm("BKPT #0");
    qspi_send_cmd(&c, wr, false, &e);
    qspi_poll_status_blk();                    /* wait for program to finish */
    

    /* 7. read it back with indirect read and compare */
    memset(buf, 0, sizeof(buf));
    memset(&c, 0, sizeof(c));
    c.instruction      = 0x0B;
    c.instruction_mode = QSPI_MODE_SINGLE;
    c.address_mode     = QSPI_MODE_SINGLE;
    c.address_size     = 0b10;
    c.address          = TEST_ADDR;
    c.dummy_cycles     = 8;
    c.data_mode        = QSPI_MODE_SINGLE;
    c.data_size        = sizeof(wr);
    qspi_send_cmd(&c, buf, true, &e);
    asm("BKPT #0");
    
    // for (int i = 0; i < (int)sizeof(wr); i++) {
    //     if (buf[i] != wr[i]) {
    //         while (1) { asm("BKPT #0"); }
    //     }
    // }

    /* 8: quad write and read*/
    // send_wren_cmd(&e);
    // qspi_quad_write_test();

    /* 9. qspi_enter_memory_mapped: read same data through the AHB window */
    qspi_enter_memory_mapped(&c);
    volatile const uint8_t *mm = (volatile const uint8_t *)(MMAP_BASE + TEST_ADDR);
    for (int i = 0; i < (int)sizeof(wr); i++) {
        if (mm[i] != wr[i]) {
            while (1) { asm("BKPT #0"); }
        }
    }
    

    /* 10. qspi_exit_memory_mapped, then indirect commands must work again */
    qspi_exit_memory_mapped();
    read_jedec_id(id, &e);
    asm("BKPT #0"); 
    

    /* Clean up: erase the scratch sector */
    send_wren_cmd(&e);

    memset(&c, 0, sizeof(c));
    c.instruction      = 0x20;
    c.instruction_mode = QSPI_MODE_SINGLE;
    c.address_mode     = QSPI_MODE_SINGLE;
    c.address_size     = 0b10;
    c.address          = TEST_ADDR;
    qspi_send_cmd(&c, NULL, false, &e);
    qspi_poll_status_blk();

}
void _start(){

    int pin = 51;
    tal_enable_clock(pin);
    tal_set_mode(pin, 2);
    tal_alternate_mode(pin, 9);
    // while(true){
    //     tal_set_pin(pin, 1);
    //     for(int i = 0; i < 10000; i++){
    //         asm("NOP");
    //     }
    //     tal_set_pin(pin, 0);
    //     for(int i = 0; i < 10000; i++){
    //         asm("NOP");
    //     }
    // }

    WRITE_FIELD(RCC_AHB3ENR, RCC_AHB3ENR_QSPIEN, 1);

    qspi_test();
    while(true){
        asm("NOP");
    }
    
}