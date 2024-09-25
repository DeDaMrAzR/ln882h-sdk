#include "colink_json_parse.h"
#include "colink_sysadapter.h"
#include "json/cJSON.h"
#include "utils/debug/log.h"
#include "usr_ctrl.h"

#include "coolkit_light.h"


typedef struct
{
    char *item;
    int (*func)(cJSON *obj, char **response);
} colink_item_entry_t;


#define COLINK_CMD_ENTRY(obj) {#obj, colink_light_set_##obj}



static int colink_light_set_switch(cJSON *obj, char **response);
static int colink_light_set_ltype(cJSON *obj, char **response);
static int colink_light_set_white(cJSON *obj, char **response);
static int colink_light_set_color(cJSON *obj, char **response);
static int colink_light_set_bright(cJSON *obj, char **response);
static int colink_light_set_goodNight(cJSON *obj, char **response);
static int colink_light_set_read(cJSON *obj, char **response);
static int colink_light_set_nightLight(cJSON *obj, char **response);
static int colink_light_set_computer(cJSON *obj, char **response);
static int colink_light_set_party(cJSON *obj, char **response);
static int colink_light_set_leisure(cJSON *obj, char **response);
static int colink_light_set_soft(cJSON *obj, char **response);
static int colink_light_set_colorful(cJSON *obj, char **response);
static int colink_light_set_timers(cJSON *obj, char **response);


extern LightState light_state_p;

colink_item_entry_t colink_item_arr[] = {
    COLINK_CMD_ENTRY(switch),
    COLINK_CMD_ENTRY(ltype),
    COLINK_CMD_ENTRY(white),
    COLINK_CMD_ENTRY(color),
    COLINK_CMD_ENTRY(bright),
    COLINK_CMD_ENTRY(goodNight),
    COLINK_CMD_ENTRY(read),
    COLINK_CMD_ENTRY(nightLight),
    COLINK_CMD_ENTRY(computer),
    COLINK_CMD_ENTRY(party),
    COLINK_CMD_ENTRY(leisure),
    COLINK_CMD_ENTRY(soft),
    COLINK_CMD_ENTRY(colorful),
    COLINK_CMD_ENTRY(timers),
};

#define COLINK_CMD_MAP_SIZE         (sizeof(colink_item_arr)/sizeof(colink_item_entry_t))
#define COLINK_LIGHT_MODE_MAP_SIZE  (12)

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



static int colink_light_set_switch(cJSON *obj, char **response)
{
    if(0 == colinkStrcmp(obj->valuestring, "on"))
    {
        Log_i("sever on instruction");
        light_state_p.on_off = true;
    }
    else if(0 == colinkStrcmp(obj->valuestring, "off"))
    {
        Log_i("sever off instruction");
        light_state_p.on_off = false;
    }

    return 0;
}

static int colink_light_set_ltype(cJSON *obj, char **response)
{
    for(int i=0;i<COLINK_LIGHT_MODE_MAP_SIZE;i++)
    {
        if(0 == colinkStrcmp(obj->valuestring, light_mode_str_map[i]))
        {
            light_state_p.mode = i;
            Log_e("ltype %d", light_state_p.mode);
            break;
        }
    }

    return 0;
}

static int colink_light_set_white(cJSON *obj, char **response)
{

    cJSON *br = cJSON_GetObjectItem(obj, "br");
    cJSON *cw = cJSON_GetObjectItem(obj, "ct");
    Log_e("json br %p, cw %p");

    if(br && cw)
    {
        light_state_p.white.br = br->valueint;
        light_state_p.white.cw = cw->valueint;
        Log_e("br %d, cw %d", br->valueint, cw->valueint);
    }
    else
    {
        Log_e("parse json failed");
    }

    return 0;
}

static int colink_light_set_color(cJSON *obj, char **response)
{
    ColorMode *color = &light_state_p.color;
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

static int colink_light_set_bright(cJSON *obj, char **response)
{
    colink_light_set_static_scene(obj, &light_state_p.bright);

    return 0;
}

static int colink_light_set_goodNight(cJSON *obj, char **response)
{
    colink_light_set_static_scene(obj, &light_state_p.good_night);

    return 0;
}

static int colink_light_set_read(cJSON *obj, char **response)
{
    colink_light_set_static_scene(obj, &light_state_p.read);

    return 0;
}

static int colink_light_set_nightLight(cJSON *obj, char **response)
{
    colink_light_set_static_scene(obj, &light_state_p.night_light);

    return 0;
}
static int colink_light_set_computer(cJSON *obj, char **response)
{
    colink_light_set_static_scene(obj, &light_state_p.work);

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

static int colink_light_set_party(cJSON *obj, char **response)
{
    colink_light_set_dynamic_scene(obj, &light_state_p.party);

    return 0;
}

static int colink_light_set_leisure(cJSON *obj, char **response)
{
    colink_light_set_dynamic_scene(obj, &light_state_p.leisure);

    return 0;
}

static int colink_light_set_soft(cJSON *obj, char **response)
{
    colink_light_set_dynamic_scene(obj, &light_state_p.soft);

    return 0;
}

static int colink_light_set_colorful(cJSON *obj, char **response)
{
    colink_light_set_dynamic_scene(obj, &light_state_p.colorful);

    return 0;
}

static int colink_light_set_timers(cJSON *obj, char **response)
{

}

int colink_net_json_parse(char *data)
{
    cJSON *json_root = NULL;
    cJSON *item_obj = NULL;
    int find = false;

    json_root = cJSON_Parse(data);
    if (!json_root)
    {
        Log_e("parse json failed");
        return -1;
    }

    for(int i=0; i < COLINK_CMD_MAP_SIZE; i++)
    {
        item_obj = cJSON_GetObjectItem(json_root, colink_item_arr[i].item);
        if (item_obj)
        {
            Log_e("item [%s] handle", colink_item_arr[i].item);
            colink_item_arr[i].func(item_obj, NULL);
            find = true;
        }
    }
    cJSON_Delete(json_root);

    if(!find)
    {
        Log_e("can not find item, parse json failed");
        return -1;
    }

    colink_light_update();

    return 0;
}

