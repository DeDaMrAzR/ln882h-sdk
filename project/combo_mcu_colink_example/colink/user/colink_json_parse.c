#include "colink_json_parse.h"
#include "colink_sysadapter.h"
#include "json/cJSON.h"
#include "utils/debug/log.h"
#include "usr_ctrl.h"

#include "coolkit_light.h"
#include "colink_light_timer.h"


typedef struct
{
    char *item;
    int (*func)(cJSON *obj, LightState *state);
} colink_item_entry_t;


#define COLINK_LIGHT_SET_ENTRY(obj)     {#obj, colink_light_set_##obj}



static int colink_light_set_switch(cJSON *obj, LightState *state);
static int colink_light_set_ltype(cJSON *obj, LightState *state);
static int colink_light_set_white(cJSON *obj, LightState *state);
static int colink_light_set_color(cJSON *obj, LightState *state);
static int colink_light_set_bright(cJSON *obj, LightState *state);
static int colink_light_set_goodNight(cJSON *obj, LightState *state);
static int colink_light_set_read(cJSON *obj, LightState *state);
static int colink_light_set_nightLight(cJSON *obj, LightState *state);
static int colink_light_set_computer(cJSON *obj, LightState *state);
static int colink_light_set_party(cJSON *obj, LightState *state);
static int colink_light_set_leisure(cJSON *obj, LightState *state);
static int colink_light_set_soft(cJSON *obj, LightState *state);
static int colink_light_set_colorful(cJSON *obj, LightState *state);
static int colink_light_control_parse(cJSON *obj, LightState *state);

static int colink_app_set_timers(cJSON *obj);
static int colink_app_set_lightScenes(cJSON *obj);


extern LightState light_state_p;

colink_item_entry_t colink_light_item_map[] = {
    COLINK_LIGHT_SET_ENTRY(switch),
    COLINK_LIGHT_SET_ENTRY(ltype),
    COLINK_LIGHT_SET_ENTRY(white),
    COLINK_LIGHT_SET_ENTRY(color),
    COLINK_LIGHT_SET_ENTRY(bright),
    COLINK_LIGHT_SET_ENTRY(goodNight),
    COLINK_LIGHT_SET_ENTRY(read),
    COLINK_LIGHT_SET_ENTRY(nightLight),
    COLINK_LIGHT_SET_ENTRY(computer),
    COLINK_LIGHT_SET_ENTRY(party),
    COLINK_LIGHT_SET_ENTRY(leisure),
    COLINK_LIGHT_SET_ENTRY(soft),
    COLINK_LIGHT_SET_ENTRY(colorful),
};

#define COLINK_LIGHT_ITEM_MAP_SIZE  (sizeof(colink_light_item_map)/sizeof(colink_item_entry_t))
/*#define COLINK_LIGHT_MODE_MAP_SIZE  (12)

const static char *light_mode_str_map[COLINK_LIGHT_MODE_MAP_SIZE] = {
    "null",
    "white",
    "color",
    "bright",
    "goodNight",
    "read",
    "nightLight",
    "computer",
    "party",
    "leisure",
    "soft",
    "colorful",
};
*/

static int colink_light_set_switch(cJSON *obj, LightState *state)
{
    if(0 == colinkStrcmp(obj->valuestring, "on"))
    {
        Log_i("sever on instruction");
        state->on_off = true;
    }
    else if(0 == colinkStrcmp(obj->valuestring, "off"))
    {
        Log_i("sever off instruction");
        state->on_off = false;
    }

    return 0;
}

static int colink_light_set_ltype(cJSON *obj, LightState *state)
{
    for(int i=2;i<COLINK_LIGHT_ITEM_MAP_SIZE;i++)
    {
        if(0 == colinkStrcmp(obj->valuestring, colink_light_item_map[i].item))
        {
            state->mode = i-1;
            Log_e("ltype %d", light_state_p.mode);
            break;
        }
    }

    return 0;
}

static int colink_light_set_white(cJSON *obj, LightState *state)
{

    cJSON *br = cJSON_GetObjectItem(obj, "br");
    cJSON *cw = cJSON_GetObjectItem(obj, "ct");
    Log_e("json br %p, cw %p");

    if(br && cw)
    {
        state->white.br = br->valueint;
        state->white.cw = cw->valueint;
        Log_e("br %d, cw %d", br->valueint, cw->valueint);
    }
    else
    {
        Log_e("parse json failed");
    }

    return 0;
}

static int colink_light_set_color(cJSON *obj, LightState *state)
{
    ColorMode *color = &state->color;
    cJSON *r = cJSON_GetObjectItem(obj, "r");
    cJSON *g = cJSON_GetObjectItem(obj, "g");
    cJSON *b = cJSON_GetObjectItem(obj, "b");
    cJSON *br = cJSON_GetObjectItem(obj, "br");
    Log_e("json r %p, g %p, b %p, br %p");

    if(r && g && b && br)
    {
        color->r = r->valueint;
        color->g = g->valueint;
        color->b = b->valueint;
        color->br = br->valueint;
        Log_e("r %d, g %d, b %d, br %d", color->r, color->g, color->b, color->br);
    }
    else
    {
        Log_e("parse json failed");
    }
}

/* ------Static Scene Mode--------*/
static int colink_light_set_static_scene(cJSON *obj, StaticSceneMode *Scene)
{
    cJSON *r = cJSON_GetObjectItem(obj, "r");
    cJSON *g = cJSON_GetObjectItem(obj, "g");
    cJSON *b = cJSON_GetObjectItem(obj, "b");
    cJSON *br = cJSON_GetObjectItem(obj, "br");
    cJSON *cw = cJSON_GetObjectItem(obj, "cw");

    Log_e("json r %p, g %p, b %p, br %p");

    if(r && g && b)
    {
        Scene->r = r->valueint;
        Scene->g = g->valueint;
        Scene->b = b->valueint;
        if(Scene->br)
            Scene->br = br->valueint;
        if(Scene->cw)
            Scene->cw = cw->valueint;
        Log_e("r %d, g %d, b %d", r->valueint, g->valueint, b->valueint);
    }
    else
    {
        Log_e("parse json failed");
    }
    
    return 0;
}

static int colink_light_set_bright(cJSON *obj, LightState *state)
{
    colink_light_set_static_scene(obj, &state->bright);

    return 0;
}

static int colink_light_set_goodNight(cJSON *obj, LightState *state)
{
    colink_light_set_static_scene(obj, &state->good_night);

    return 0;
}

static int colink_light_set_read(cJSON *obj, LightState *state)
{
    colink_light_set_static_scene(obj, &state->read);

    return 0;
}

static int colink_light_set_nightLight(cJSON *obj, LightState *state)
{
    colink_light_set_static_scene(obj, &state->night_light);

    return 0;
}
static int colink_light_set_computer(cJSON *obj, LightState *state)
{
    colink_light_set_static_scene(obj, &state->work);

    return 0;
}

/* ------Dynamic Scene Mode--------*/
static int colink_light_set_dynamic_scene(cJSON *obj, DynamicSceneMode *Scene)
{
    cJSON *r = cJSON_GetObjectItem(obj, "r");
    cJSON *g = cJSON_GetObjectItem(obj, "g");
    cJSON *b = cJSON_GetObjectItem(obj, "b");
    cJSON *br = cJSON_GetObjectItem(obj, "br");
    cJSON *tf = cJSON_GetObjectItem(obj, "tf");
    cJSON *sp = cJSON_GetObjectItem(obj, "sp");

    Log_e("json r %p, g %p, b %p, br %p");

    if(r && g && b)
    {
        Scene->r = r->valueint;
        Scene->g = g->valueint;
        Scene->b = b->valueint;
        if(Scene->br)
            Scene->br = br->valueint;
        if(Scene->tf)
            Scene->tf = tf->valueint;
        if(Scene->sp)
            Scene->sp = sp->valueint;
        Log_e("r %d, g %d, b %d", r->valueint, g->valueint, b->valueint);
    }
    else
    {
        Log_e("parse json failed");
    }
    
    return 0;
}

static int colink_light_set_party(cJSON *obj, LightState *state)
{
    colink_light_set_dynamic_scene(obj, &state->party);

    return 0;
}

static int colink_light_set_leisure(cJSON *obj, LightState *state)
{
    colink_light_set_dynamic_scene(obj, &state->leisure);

    return 0;
}

static int colink_light_set_soft(cJSON *obj, LightState *state)
{
    colink_light_set_dynamic_scene(obj, &state->soft);

    return 0;
}

static int colink_light_set_colorful(cJSON *obj, LightState *state)
{
    colink_light_set_dynamic_scene(obj, &state->colorful);

    return 0;
}

static int colink_app_set_timers(cJSON *obj)
{
    cJSON *json_root = obj;
    cJSON *timers_p = NULL;
    cJSON *mId = NULL;
    cJSON *one_timer_p = NULL;
    cJSON *timer_do_p = NULL;
    cJSON *timer_startDo_p = NULL;
    cJSON *timer_endDo_p = NULL;
    cJSON *json_temp_p = NULL;
    uint8_t timer_num = 0;
    uint8_t i = 0;
    LightState state;
    colink_light_timer cfg_timer;
    bool find = false;

    if (!json_root)
    {
        colinkPrintf("parse json failed\r\n");
        return find;
    }
    timers_p = cJSON_GetObjectItem(json_root, "timers");

    if (!timers_p)
    {
        colinkPrintf("no timer item\r\n");
        return find;
    }

    timer_num = cJSON_GetArraySize(timers_p);
    if(timer_num) {
        find = true;
    }
    colink_light_tmr_clear();

    for (i = 0; i < timer_num; i++)
    {
        memset(&cfg_timer, 0, sizeof(cfg_timer));
        one_timer_p = cJSON_GetArrayItem(timers_p, i);

        mId = cJSON_GetObjectItem(one_timer_p, "mId");
        strcpy(cfg_timer.mid, mId->valuestring);
        colinkPrintf("timer mid: %s\r\n", mId->valuestring);

        json_temp_p = cJSON_GetObjectItem(one_timer_p, "enabled");
        cfg_timer.enable = json_temp_p->valueint;
        colinkPrintf("timer enable: %d\r\n", cfg_timer.enable);

        json_temp_p = cJSON_GetObjectItem(one_timer_p, "type");
        if (!colinkStrcmp(json_temp_p->valuestring, "once"))
        {
            colinkPrintf("timer type: once\r\n");
            cfg_timer.type = 0;
            timer_do_p = cJSON_GetObjectItem(one_timer_p, "do");
            colink_light_control_parse(timer_do_p, &state);
            colink_light_state_ntoh(&state, &cfg_timer.light);

            json_temp_p = cJSON_GetObjectItem(timer_do_p, "switch");
            colinkPrintf("timer do: switch %s\r\n", json_temp_p->valuestring);
            if(0 == colinkStrcmp(json_temp_p->valuestring, "on"))
            {
                cfg_timer.enable = true;
            }
            else if(0 == colinkStrcmp(json_temp_p->valuestring, "off"))
            {
                cfg_timer.enable = false;
            }
        }
        else if (!colinkStrcmp(json_temp_p->valuestring, "repeat"))
        {
            colinkPrintf("timer type: repeat\r\n");
            cfg_timer.type = 1;
            timer_do_p = cJSON_GetObjectItem(one_timer_p, "do");
            colink_light_control_parse(timer_do_p, &state);
            colink_light_state_ntoh(&state, &cfg_timer.light);
            json_temp_p = cJSON_GetObjectItem(timer_do_p, "switch");
            colinkPrintf("timer do: switch %s\r\n", json_temp_p->valuestring);
            if(0 == colinkStrcmp(json_temp_p->valuestring, "on"))
            {
                cfg_timer.enable = true;
            }
            else if(0 == colinkStrcmp(json_temp_p->valuestring, "off"))
            {
                cfg_timer.enable = false;
            }
        }
        else if (!colinkStrcmp(json_temp_p->valuestring, "duration"))
        {
            colinkPrintf("timer type: duration\r\n");
            cfg_timer.type = 2;
            timer_startDo_p = cJSON_GetObjectItem(one_timer_p, "startDo");
            json_temp_p = cJSON_GetObjectItem(timer_startDo_p, "switch");

            colinkPrintf("timer start do: switch %s\r\n", json_temp_p->valuestring);
            timer_endDo_p = cJSON_GetObjectItem(one_timer_p, "endDo");
            json_temp_p = cJSON_GetObjectItem(timer_endDo_p, "switch");
            colinkPrintf("timer end do: switch %s\r\n", json_temp_p->valuestring);
        }
        json_temp_p = cJSON_GetObjectItem(one_timer_p, "at");
        colink_light_parse_time(json_temp_p->valuestring, &cfg_timer);
        colink_light_tmr_insert(&cfg_timer);
        colinkPrintf("timer at: %d\r\n", cfg_timer.time);
    }

    return find;
}

static int colink_app_set_lightScenes(cJSON *obj)
{

    return 0;
}

static int colink_light_control_parse(cJSON *obj, LightState *state)
{
    cJSON *item_obj = NULL;

    bool find = false;
    for(int i=0; i < COLINK_LIGHT_ITEM_MAP_SIZE; i++)
    {
        item_obj = cJSON_GetObjectItem(obj, colink_light_item_map[i].item);
        if (item_obj)
        {
            Log_e("item [%s] handle", colink_light_item_map[i].item);
            colink_light_item_map[i].func(item_obj, state);
            find = true;
        }
    }

    return find;
}

int colink_net_json_parse(char *data)
{
    cJSON *json_root = NULL;
    LightState state = light_state_p;

    json_root = cJSON_Parse(data);
    if (!json_root)
    {
        Log_e("parse json failed");
        return -1;
    }

    if(colink_light_control_parse(json_root, &state)) {
        light_state_p = state;
        colink_light_update();
    } else if(colink_app_set_timers(json_root)) {
        colink_light_tmr_save();
    } else if(colink_app_set_lightScenes(json_root)) {

    } else{
    }

    cJSON_Delete(json_root);

    return 0;
}

