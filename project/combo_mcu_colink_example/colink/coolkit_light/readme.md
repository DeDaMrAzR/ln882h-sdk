<!-- 

for example :

CoolkitLightInfo light_info_p = {
.device_type = DEVICE_INIT_TYPE,

// .driver_mode = DEVICE_DRIVER_IIC_BP5758D,                // 客户实际样品配置 IIC
// .output_chl[0] = DEVICE_INIT_OUTPUT_CHANNEL_1,
// .output_chl[1] = DEVICE_INIT_OUTPUT_CHANNEL_2,
// .output_chl[2] = DEVICE_INIT_OUTPUT_CHANNEL_3,
// .output_chl[3] = DEVICE_INIT_OUTPUT_CHANNEL_4,
// .output_chl[4] = DEVICE_INIT_OUTPUT_CHANNEL_5,

.driver_mode = DEVICE_DRIVER_PWM_05,                        // 客户实际样品配置 PWM
.output_chl[0] = DEVICE_INIT_OUTPUT_CHANNEL_5,
.output_chl[1] = DEVICE_INIT_OUTPUT_CHANNEL_4,
.output_chl[2] = DEVICE_INIT_OUTPUT_CHANNEL_3,
.output_chl[3] = DEVICE_INIT_OUTPUT_CHANNEL_2,
.output_chl[4] = DEVICE_INIT_OUTPUT_CHANNEL_1,

.pwm_freq.cw = DEVICE_INIT_PWM_FREQ_CW,
.pwm_freq.rgb = DEVICE_INIT_PWM_FREQ_RGB,
.current.cw = DEVICE_INIT_CURRENT_CW,
.current.rgb = DEVICE_INIT_CURRENT_RGB,
.white_balance.r = DEVICE_INIT_WHITE_BALANCE_R,
.white_balance.g = DEVICE_INIT_WHITE_BALANCE_G,
.white_balance.b = DEVICE_INIT_WHITE_BALANCE_B,
.low_br = DEVICE_INIT_BRIGHTNESS_LOW,
.max_br.cw = DEVICE_INIT_BRIGHTNESS_MAX_CW,
.max_br.rgb = DEVICE_INIT_BRIGHTNESS_MAX_RGB,
.power_cw = DEVICE_INIT_POWER_CW,
.power_rgb = DEVICE_INIT_POWER_RGB,
.change_time = DEVICE_INIT_CHANGE_TIME,
.slowly_on_time = DEVICE_INIT_SLOWLY_ON_TIME,
.slowly_off_time = DEVICE_INIT_SLOWLY_OFF_TIME,
.led_beads.enable = DEVICE_INIT_LED_BEADS_STATUS,
.led_beads.cw_gamma_point = DEVICE_INIT_LED_BEADS_GAMMA_POINT_CW,
.led_beads.cw_gamma = DEVICE_INIT_LED_BEADS_GAMMA_CW,
.led_beads.rgb_gamma_point = DEVICE_INIT_LED_BEADS_GAMMA_POINT_RGB,
.led_beads.rgb_gamma = DEVICE_INIT_LED_BEADS_GAMMA_RGB,
.led_beads.rgb_bead.red_x = 6847,
.led_beads.rgb_bead.red_y = 3107,
.led_beads.rgb_bead.red_Y = 156060,
.led_beads.rgb_bead.green_x = 2868,
.led_beads.rgb_bead.green_y = 5947,
.led_beads.rgb_bead.green_Y = 1490600,
.led_beads.rgb_bead.blue_x = 1515,
.led_beads.rgb_bead.blue_y = 295,
.led_beads.rgb_bead.blue_Y = 182010,

.local_key.enable = DEVICE_INIT_LOCAL_KEY_STATUS,
.local_key.io = DEVICE_INIT_LOCAL_KEY_GPIO,
.local_key.level = DEVICE_INIT_LOCAL_KEY_LEVEL,
};

int main(void)
{
    LightState light_state_p = {0};

    /**< The following is the test code. For device functions, refer to the actual requirements document */ 
    if (ERROR_CODE_SUCCESS == coolkitLghtInit(light_info_p))
    {
        log_printf("init ok\r\n");
    }

    /**< The following is the test code. For device functions, refer to the actual requirements document */ 
    coolkitLightSetOnoff(1);
    coolkitLightGetState(&light_state_p);
    log_printf("get onoff : %d\n", light_state_p.on_off);

    log_printf("Power on the maximum brightness cold light!\r\n");
    OS_MsDelay(1000);
    coolkitLightSetWhiteMode(100, 100);

    log_printf("factory test!(semi-finished product)\r\n");
    OS_MsDelay(1000);
    coolkitLightEnterFactoryMode();

    log_printf("Confirm whether the equipment has been in the production test process before!(finished product)\r\n");
    OS_MsDelay(10000);
    coolkitLightIsInAgingTest();

    log_printf("Device signal is abnormal, output prompt light effect!(finished product)\r\n");
    OS_MsDelay(1000);
    coolkitLightAgeTestRssiLow();

#if 0
    log_printf("The equipment starts the production test process 1, that is, the aging process!(finished product)\r\n");
    OS_MsDelay(10000);
    coolkitLightStartFactoryProcess1AndAgingTest();
#endif

#if 0
    log_printf("The equipment starts the production test process 2!(finished product)\r\n");
    OS_MsDelay(10000);
    coolkitLightStartFactoryProcess2();
#endif

    log_printf("pair mode, breathe!\r\n");
    OS_MsDelay(10000);
    coolkitLightSetHintEffect(LIGHT_EFFECT_PAIRING_SLOW_FLASH);

    log_printf("Distribution network success, maximum brightness warm light!\r\n");
    OS_MsDelay(1000);
    coolkitLightSetWhiteMode(100, 0);

    log_printf("Dimmed, red!\r\n");
    OS_MsDelay(1000);
    coolkitLightSetColorMode(100, 255, 0, 0);

    log_printf("Dimmed, green!\r\n");
    OS_MsDelay(1000);
    coolkitLightSetColorMode(100, 0, 255, 0);

    log_printf("Dimmed, blue!\r\n");
    OS_MsDelay(1000);
    coolkitLightSetColorMode(100, 0, 0, 255);

    log_printf("off light!\r\n");
    OS_MsDelay(1000);
    coolkitLightSetOnoff(0);

    log_printf("on light!\r\n");
    OS_MsDelay(1000);
    coolkitLightSetOnoff(1);

    log_printf("Scene mode, bright!\r\n");
    OS_MsDelay(1000);
    coolkitLightSetStaticSceneMode(LIGHT_MODE_BRIGHT, 0, 0);

    log_printf("Scene mode, night light!\r\n");
    OS_MsDelay(1000);
    coolkitLightSetStaticSceneMode(LIGHT_MODE_NIGHT_LIGHT, 0, 0);

    log_printf("Scene mode, good night!\r\n");
    OS_MsDelay(1000);
    coolkitLightSetStaticSceneMode(LIGHT_MODE_GOOD_NIGHT, 0, 0);

    log_printf("Scene mode, read!\r\n");
    OS_MsDelay(1000);
    coolkitLightSetStaticSceneMode(LIGHT_MODE_READ, 0, 0);

    // log_printf("Scene mode, work!\r\n");
    // OS_MsDelay(1000);
    // coolkitLightSetStaticSceneMode(LIGHT_MODE_WORK, 100, 0);

    // log_printf("Scene mode, bright cw!\r\n");
    // OS_MsDelay(1000);
    // coolkitLightSetStaticSceneMode(LIGHT_MODE_BRIGHT_CW, 100, 0);

    // log_printf("Scene mode, good night cw!\r\n");
    // OS_MsDelay(1000);
    // coolkitLightSetStaticSceneMode(LIGHT_MODE_GOOD_NIGHT_CW, 100, 0);

    // log_printf("Scene mode, read cw!\r\n");
    // OS_MsDelay(1000);
    // coolkitLightSetStaticSceneMode(LIGHT_MODE_READ_CW, 100, 0);


    log_printf("Scene mode, party + static mode!\r\n");
    OS_MsDelay(1000);
    coolkitLightSetDynamicSceneMode(LIGHT_MODE_PARTY, 80, 0, 255, 98, LIGHT_TF_STATIC_MODE, 1);

    log_printf("Scene mode, party + gradient mode!\r\n");
    OS_MsDelay(5000);
    coolkitLightSetDynamicSceneMode(LIGHT_MODE_PARTY, 80, 0, 255, 98, LIGHT_TF_GRADIENT_MODE, 1);

    log_printf("Scene mode, party + jump mode!\r\n");
    OS_MsDelay(5000);
    coolkitLightSetDynamicSceneMode(LIGHT_MODE_PARTY, 80, 0, 255, 98, LIGHT_TF_JUMP_MODE, 1);
    OS_MsDelay(5000);

    RgbList rgb_list = {
        .rgb_info[0].r = 255,
        .rgb_info[0].g = 0,
        .rgb_info[0].b = 0,
        .rgb_info[0].set_flag = 1,

        .rgb_info[1].r = 0,
        .rgb_info[1].g = 255,
        .rgb_info[1].b = 0,
        .rgb_info[1].set_flag = 1,

        .rgb_info[2].r = 0,
        .rgb_info[2].g = 0,
        .rgb_info[2].b = 255,
        .rgb_info[2].set_flag = 1,

        .rgb_info[3].r = 255,
        .rgb_info[3].g = 255,
        .rgb_info[3].b = 0,
        .rgb_info[3].set_flag = 1,

        .rgb_info[4].r = 255,
        .rgb_info[4].g = 0,
        .rgb_info[4].b = 255,
        .rgb_info[4].set_flag = 1,

        .rgb_info[5].r = 255,
        .rgb_info[5].g = 0,
        .rgb_info[5].b = 255,
        .rgb_info[5].set_flag = 1,

        .rgb_info[6].r = 0,
        .rgb_info[6].g = 255,
        .rgb_info[6].b = 255,
        .rgb_info[6].set_flag = 1,

        .rgb_info[7].r = 255,
        .rgb_info[7].g = 255,
        .rgb_info[7].b = 255,
        .rgb_info[7].set_flag = 1,
    };

    log_printf("Scene mode, party + jump mode(rgb list)!\r\n");
    OS_MsDelay(1000);
    coolkitLghtSetColorChangeSceneMode(LIGHT_MODE_PARTY_RGB, 100, LIGHT_TF_JUMP_MODE, 30, rgb_list);

    log_printf("Scene mode, party + jump mode(rgb list)!\r\n");
    OS_MsDelay(5000);
    coolkitLghtSetColorChangeSceneMode(LIGHT_MODE_PARTY_RGB, 100, LIGHT_TF_FLASH_MODE, 50, rgb_list);
    
    log_printf("Scene mode, party + jump mode(rgb list)!\r\n");
    OS_MsDelay(5000);
    coolkitLghtSetColorChangeSceneMode(LIGHT_MODE_PARTY_RGB, 80, LIGHT_TF_GRADIENT_MODE, 80, rgb_list);

    log_printf("Scene mode, party + jump mode(rgb list)!\r\n");
    OS_MsDelay(5000);
    coolkitLghtSetColorChangeSceneMode(LIGHT_MODE_PARTY_RGB, 80, LIGHT_TF_BREATH_MODE, 80, rgb_list);

    log_printf("rhythm mode!\r\n");
    OS_MsDelay(5000);
    coolkitLightSetRhythmMode(100, 255, 255, 100);

    /**< The configuration item is restored to factory Settings */
    // coolkitLightSetDefault();

    while (1)
    {
        OS_MsDelay(100);
    }
} 




-------------------------------------------------------------------------------------------------------------------------------------------------------------------



log_printf("rhythm test start!\r\n");



log_printf("Rhythmic target device recognition!\r\n");
// path: /zeroconf/identify
// Body: {"sequence":"1728723139033","deviceid":"10022b0bfb","selfApikey":"6c8fffc4-e090-4a45-a997-cc3b00446f1b","iv":"ODg5ODIzMTIwMTQ0NTA0Nw==","encrypt":true,"data":"YzQbYayznGiQDhPlhxBcBQ=="}
log_printf("\n\n\n");
memset(decrypt_data, 0 , 512);
// factory lisence : Y 10022b0bfb 666af126-2b19-49cc-986a-6d42cf5a6b2e d0:27:03:cc:d7:c8 d0:27:03:cc:d7:c9 CK-BL602-IIC-ABC-04 136
coolkitLightLanDecrypt("ODg5ODIzMTIwMTQ0NTA0Nw==", "YzQbYayznGiQDhPlhxBcBQ==", "666af126-2b19-49cc-986a-6d42cf5a6b2e", decrypt_data);
log_printf("decrypt data : %s\n\n",  decrypt_data);
// decrypt data : {"identify":1}

// rhythm identify
if (1) // "identify":1
{
    coolkitLightRhythmIdentify();
}
OS_MsDelay(2000);



log_printf("rhythm start!\r\n");
// path: /zeroconf/rhythmMode
// Body: {"sequence":"1728723152831","deviceid":"10022b0bfb","selfApikey":"6c8fffc4-e090-4a45-a997-cc3b00446f1b","iv":"MTg0NzQ4MDc5MjA3MDI4Nw==","encrypt":true,"data":"acLndF/QjTbl/FiAKl5kYtYycyvnZc8mOkgci3SzKbno0GNfMA5xVKOUX4QveMnMUtSO1morU9DiyLtpzyrz2O5MIgd9hhSnApyZMOjv9hZcwJcGb2NFd5PQApNio5tm"}
log_printf("\n\n\n");
memset(decrypt_data, 0 , 512);
// factory lisence : Y 10022b0bfb 666af126-2b19-49cc-986a-6d42cf5a6b2e d0:27:03:cc:d7:c8 d0:27:03:cc:d7:c9 CK-BL602-IIC-ABC-04 136
coolkitLightLanDecrypt("MTg0NzQ4MDc5MjA3MDI4Nw==", "acLndF/QjTbl/FiAKl5kYtYycyvnZc8mOkgci3SzKbno0GNfMA5xVKOUX4QveMnMUtSO1morU9DiyLtpzyrz2O5MIgd9hhSnApyZMOjv9hZcwJcGb2NFd5PQApNio5tm", 
                        "666af126-2b19-49cc-986a-6d42cf5a6b2e", decrypt_data);
log_printf("decrypt data : %s\n",  decrypt_data);
// decrypt data : {"rhythm":1,"cm":"xyYL","rid":1,"token":1535674411,"ip":"255.255.255.255","port":8082}

// "rhythm":1
coolkitLightRhythmStart(1535674411, 1);



// UDP received rhythm tone color command
// {"token":1535674411,"seq":45,"rd":[{"rid":1,"cd":[3089,5929,7258,85],"isSuccessStart":true}]}
uint16_t cd[][4] = {
    {6401, 3300, 2126, 1023},
    {6114, 3527, 2482, 500},
    {6114, 3527, 2482, 10},
    {6114, 3527, 2482, 200},
    {6114, 3527, 2482, 400},
    {6114, 3527, 2482, 700},
    {6114, 3527, 2482, 100},
    {5442, 4061, 3644, 500},
    {4193, 5053, 9278, 1023},
    {3747, 5407, 8260, 100},
    {3350, 5722, 7603, 345},
    {3089, 5929, 7258, 85}
};

uint8_t udp_seq[] = {1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12};
uint8_t last_seq = 0xff;

while (1)
{
    if (last_seq != udp_seq[cnt])
    {
        log_printf("rhythm param update!\r\n");
        
        last_seq = udp_seq[cnt];
        /**< The token parameter and rid passed by the rhythmic update interface must be the same as that passed by the open interface; otherwise, the command is discarded. */
        coolkitLightRhythmUpdate(1535674411, 1, cd[cnt]);
        cnt ++;
        if (cnt >= (sizeof(cd) / sizeof(cd[0])))
        {
            cnt = 0;
            if (cnt == 0)
            {
                coolkitLightRhythmStateGet(&rhythm_onoff, &rhythm_token, &rhythm_rid);
                log_printf("rhythm status : \nonoff: %d\ntoken: %d\nrid: %d!\r\n", rhythm_onoff, rhythm_token, rhythm_rid);

                // "rhythm":0
                coolkitLightRhythmStop();
            }
        }
    }
    else
    {
        cnt ++;
    }

    OS_MsDelay(1000);
}

-->
