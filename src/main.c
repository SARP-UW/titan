
#include "peripheral/gpio.h"
#include "peripheral/watchdog.h"
#include "internal/alloc.h"
#include "peripheral/uart.h"
#include "peripheral/pwm.h"
#include "peripheral/spi.h"
#include "peripheral/systick.h"
#include <stdio.h>

#include "devices/gnss.h"
#include "peripheral/errc.h"
#include <stdint.h>

// NOLINTNEXTLINE(readability-identifier-naming)
// NOLINTNEXTLINE(readability-identifier-naming)
void _start() { // NOLINT(misc-use-internal-linkage)
    asm("BKPT #0");
    enum ti_errc_t err = TI_ERRC_NONE;

    // GPS chip select
    uint8_t gps_cs_pin = 20;  // PF6 (wrong: QSPI flash IO3)
    //uint8_t gps_cs_pin = 126;   // PG13 = GNSS_SPI_CS in pinout.h
    //CHECCCKKK THISSSSS

    // Initialize SPI3 in mode 0. GNSS CS first, then every other SPI3
    // device's CS so they're all held high (deselected).
    uint8_t ss_list[] = {126, 76, 77, 114, 115, 116, 117, 120, 121, 122, 123, 124, 125};

    asm("BKPT #0");
    spi_init(3, 0, ss_list, sizeof ss_list, &err);
    asm("BKPT #0");

    if (err != TI_ERRC_NONE) {
        asm("BKPT #0");
    }

    if (err != TI_ERRC_NONE) {
   //     printf("FAIL: spi_init\n");
     //   printf("Error code: %d\n", (int)err);
         asm("BKPT #0");
    }





  //  printf("PASS: SPI2 initialized\n");

    // Create GPS device
    gnss_t gps = {0};

    // WHITCH SPI PERIPHERAL
    gps.spi_config.spi_inst = 3;
    // WHICH CHIP SELECT
    gps.spi_config.ss_pin = gps_cs_pin;

    // Create UBX CFG-RATE payload.
    ubx_cfg_rate_t rate_cfg = {0};

    rate_cfg.measRate = 1000;
    rate_cfg.navRate = 1;
    rate_cfg.timeRef = 0;

    // TEST 1: Send a UBX configuration message without acknowledgmenet.
   // printf("TTEST 1: Send a UBX configuration message. esting ubx_send_msg...\n");

    err = TI_ERRC_NONE;

    // sendinga: B5 62 06 08 06 00 E8 03 01 00 00 00 00 37
    asm("BKPT #0");
    ubx_send_msg(
        &gps,
        UBX_CLASS_CFG,
        UBX_CFG_RATE,
        &rate_cfg,
        sizeof(rate_cfg),
        &err
    );
    asm("BKPT #0");

    if (err != TI_ERRC_NONE) {
        // printf("FAIL: ubx_send_msg\n");
        // printf("Error code: %d\n", (int)err);
           asm("BKPT #0");
    }



 //   printf("PASS: SPI transmission completed\n");

    // TEST 2: Send configuration and wait for ACK. WITH acklowledgment. 
 //   printf("TEST 2: Send configuration and wait for ACK. Testing ubx_configure...\n");

 // Byte(s)   What it is        When it changes
//1–2       B5 62 (sync)      Never. Every UBX message starts with these.
//3         Class             Different kind of message (CFG = 06, NAV = 01, ACK = 05).
//4         Message ID        Different message within that class (RATE = 08, NAV5 = 24).
//5–6       Payload length    Depends on message type: RATE = 6, NAV5 = 36, poll = 0.
//7 … N     Payload           Whenever you change a value in the struct (only if length > 0).
//last 2    Checksum          Whenever anything in bytes 3 … N changes.

//Byte:            1  2 | 3  4 | 5  6 | 7  8  9  10 11 12 ... | checksum
//CFG-RATE 1 Hz:  B5 62 | 06 08 | 06 00 | E8 03 01 00 00 00     | 00 37
//CFG-RATE 5 Hz:  B5 62 | 06 08 | 06 00 | C8 00 01 00 00 00     | DD 68
//NAV-PVT poll:   B5 62 | 01 07 | 00 00 | (no payload)          | 08 19
//ACK (reply):    B5 62 | 05 01 | 02 00 | 06 08                 | 16 3F
//CFG-NAV5:       B5 62 | 06 24 | 24 00 | 01 00 08 00 ... (36)   | ?? ??
    err = TI_ERRC_NONE;
    // recieving good B5 62 05 01 02 00 06 08 16 3F     ← ACK for CFG-RATE
    // something wrong with values sent B5 62 05 00 02 00 06 08 15 3A
    asm("BKPT #0");
    ubx_configure(
        &gps,
        UBX_CLASS_CFG,
        UBX_CFG_RATE,
        &rate_cfg,
        sizeof(rate_cfg),
        &err
    );
   // asm("BKPT #0");

    if (err != TI_ERRC_NONE) {
        // printf("FAIL: ubx_configure\n");
        // printf("Error code: %d\n", (int)err);
           asm("BKPT #0");
    }
    
    // printf("PASS: GPS acknowledged CFG-RATE\n");

      // TEST 3: Send a DIFFERENT type of configuration (CFG-MSG) and wait for ACK.
  //   printf("TEST 3: Send CFG-MSG and wait for ACK. Testing ubx_configure...\n");

      // CFG-MSG payload (3 bytes): which message, and how often to send it on this port
      uint8_t msg_cfg[3] = {
          0x01,   // msgClass = NAV
          0x07,   // msgID    = PVT
          0x00    // rate     = 0 (don't send it by itself; we poll it). Already the default.
      };

  //Byte:            1  2 | 3  4 | 5  6 | 7  8  9   | checksum
  //sending CFG-MSG: B5 62 | 06 01 | 03 00 | 01 07 00  | 12 50
  //ACK (good):      B5 62 | 05 01 | 02 00 | 06 01     | 0F 38
  //NAK (rejected):  B5 62 | 05 00 | 02 00 | 06 01     | 0E 33

    err = TI_ERRC_NONE;
    // sending        B5 62 06 01 03 00 01 07 00 12 50
    // recieving good B5 62 05 01 02 00 06 01 0F 38     ← ACK for CFG-MSG   -> err = TI_ERRC_NONE (0)
    // something wrong with values sent B5 62 05 00 02 00 06 01 0E 33  ← NAK -> err = TI_ERRC_DEVICE (8)
    // nothing came back                                                     -> err = TI_ERRC_TIMEOUT (4)
    asm("BKPT #0");
    ubx_configure(
        &gps,
        UBX_CLASS_CFG,
        0x01,              // CFG-MSG message ID
        msg_cfg,
        sizeof(msg_cfg),
        &err
    );
   // asm("BKPT #0");

    if (err != TI_ERRC_NONE) {
        // printf("FAIL: ubx_configure CFG-MSG\n");
        // printf("Error code: %d\n", (int)err);
           asm("BKPT #0");
    }




    // // TEST 3 INITIALIZE ALL FOUR CONFIGURATIONS
    // printf("TEST 3: Testing gnss_init...\n");
    // // Configure GPS
    gps.config.meas_rate_ms = 1000;
    gps.config.dyn_model = GNSS_DYN_PORTABLE;
    gps.config.power_mode = GNSS_POWER_CONTINUOUS;
    gps.config.constellation_mask = GNSS_CONSTELLATION_GPS;

    asm("BKPT #0");
    gnss_init(&gps, &err);
    asm("BKPT #0");

    if (err != TI_ERRC_NONE) {
    //    printf("FAIL: gnss_init\n");
      //  printf("Error code: %d\n", (int)err);
          asm("BKPT #0");
    }

  ///  printf("PASS: GPS initialized: %u\n",
       //    (unsigned)gps.initialized);

    // TEST 4: Get navigation data.
  //  printf("\nTEST 4: Get navigation data. TESTING gnss_get_pvt...\n");

    gnss_pvt_t pvt = {0};

    err = TI_ERRC_NONE;

    asm("BKPT #0");
    gnss_get_pvt(&gps, &pvt, &err);
    asm("BKPT #0");

    if (err != TI_ERRC_NONE) {
    //    printf("FAIL: gnss_get_pvt\n");
     //   printf("Error code: %d\n", (int)err);
        asm("BKPT #0");
    }

    // printf("PASS: gnss_get_pvt\n");

    // printf("Date: %04u-%02u-%02u\n",
    //        (unsigned)pvt.year,
    //        (unsigned)pvt.month,
    //        (unsigned)pvt.day);

    // printf("Time: %02u:%02u:%02u UTC\n",
    //        (unsigned)pvt.hour,
    //        (unsigned)pvt.min,
    //        (unsigned)pvt.sec);

    // printf("Fix type: %d\n", (int)pvt.fix);
    // printf("Satellites: %u\n",
    //        (unsigned)pvt.num_sv);

    // printf("Latitude: %ld (degrees x 1e-7)\n",
    //        (long)pvt.lat);
    // printf("Longitude: %ld (degrees x 1e-7)\n",
    //        (long)pvt.lon);

    // printf("Height: %ld mm\n",
    //        (long)pvt.height);
    // printf("Altitude above sea level: %ld mm\n",
    //        (long)pvt.h_msl);

    // printf("Velocity North: %ld mm/s\n",
    //        (long)pvt.vel_n);
    // printf("Velocity East: %ld mm/s\n",
    //        (long)pvt.vel_e);
    // printf("Velocity Down: %ld mm/s\n",
    //        (long)pvt.vel_d);

    // printf("Position DOP (x 0.01): %u\n",
    //        (unsigned)pvt.p_dop);

    // printf("\n===== GNSS TESTS COMPLETE =====\n");

    while (1) {
    }
}