#include <application.h>

#define SERVICE_INTERVAL_INTERVAL (60 * 60 * 1000)

#define TEMPERATURE_PUB_NO_CHANGE_INTEVAL (10 * 60 * 1000) // 10 minutes
#define TEMPERATURE_PUB_VALUE_CHANGE 0.2f
#define TEMPERATURE_UPDATE_SERVICE_INTERVAL (1 * 1000)
#define TEMPERATURE_UPDATE_NORMAL_INTERVAL (10 * 1000) // 10 seconds

#define BATTERY_UPDATE_INTERVAL (60 * 60 * 1000) // 1 hour

#define SWITCH_RELAY_OFF_INTERVAL (15 * 60 * 1000) // 15 minutes

// LED instance
twr_led_t led;

// Thermometer instance
twr_tmp112_t tmp112;
static event_param_t temperature_event_param = {.next_pub = 0};

twr_button_t button;

twr_module_relay_t relay;

bool isHeatingOn = 0;
bool isPlaned = 0;

twr_scheduler_task_id_t switchOffRelayTaskId;

void turn_off_relay_task(void *param);
void twr_change_heating_state(uint64_t *id, const char *topic, void *value, void *param);

static const twr_radio_sub_t subs[] = {
    {"heating/-/set/state", TWR_RADIO_SUB_PT_INT, twr_change_heating_state, (void *) true}
};

void twr_change_heating_state(uint64_t *id, const char *topic, void *value, void *param)
{
    int val = *(int *)value;
    if(isHeatingOn != val)
    {
        if(val)
        {
            if(!isPlaned)
            {
                isPlaned = true;
                twr_scheduler_plan_relative(switchOffRelayTaskId, SWITCH_RELAY_OFF_INTERVAL);
            }
        }
        isHeatingOn = val;
        twr_log_debug("Heating state changed: %d", val);
        twr_module_relay_set_state(&relay, val);
    }
}

void button_event_handler(twr_button_t *self, twr_button_event_t event, void *event_param)
{
    (void) self;
    (void) event_param;

    if (event == TWR_BUTTON_EVENT_CLICK)
    {
        isHeatingOn = !isHeatingOn;
        twr_module_relay_toggle(&relay);
    }
}

void tmp112_event_handler(twr_tmp112_t *self, twr_tmp112_event_t event, void *event_param)
{
    float value;
    event_param_t *param = (event_param_t *)event_param;

    if (event == TWR_TMP112_EVENT_UPDATE)
    {
        if (twr_tmp112_get_temperature_celsius(self, &value))
        {
            if ((fabsf(value - param->value) >= TEMPERATURE_PUB_VALUE_CHANGE) || (param->next_pub < twr_scheduler_get_spin_tick()))
            {
                twr_radio_pub_temperature(param->channel, &value);

                param->value = value;
                param->next_pub = twr_scheduler_get_spin_tick() + TEMPERATURE_PUB_NO_CHANGE_INTEVAL;
            }
        }
    }
}

void battery_event_handler(twr_module_battery_event_t event, void *event_param)
{
    (void) event;
    (void) event_param;

    float voltage;

    if (event == TWR_MODULE_BATTERY_EVENT_UPDATE)
    {
        if (twr_module_battery_get_voltage(&voltage))
        {
            twr_radio_pub_battery(&voltage);
        }
    }
    if(event == TWR_MODULE_BATTERY_EVENT_LEVEL_CRITICAL)
    {
        twr_radio_pub_string("battery/level", "CRITICAL");
    }
}

void turn_off_relay_task(void *param)
{
    (void) param;

    twr_log_debug("Switching off relay after %d minutes", SWITCH_RELAY_OFF_INTERVAL / 60000);

    twr_module_relay_set_state(&relay, false);
    isHeatingOn = false;
    isPlaned = false;
}

void switch_to_normal_mode_task(void *param)
{
    twr_tmp112_set_update_interval(&tmp112, TEMPERATURE_UPDATE_NORMAL_INTERVAL);

    twr_scheduler_unregister(twr_scheduler_get_current_task_id());
}

// Application initialization function which is called once after boot
void application_init(void)
{
    // Initialize logging
    twr_log_init(TWR_LOG_LEVEL_DUMP, TWR_LOG_TIMESTAMP_ABS);

    // Initialize LED
    twr_led_init(&led, TWR_GPIO_LED, false, 0);
    twr_led_pulse(&led, 2000);

    // Initialize thermometer sensor on core module
    temperature_event_param.channel = TWR_RADIO_PUB_CHANNEL_R1_I2C0_ADDRESS_ALTERNATE;
    twr_tmp112_init(&tmp112, TWR_I2C_I2C0, 0x49);
    twr_tmp112_set_event_handler(&tmp112, tmp112_event_handler, &temperature_event_param);
    twr_tmp112_set_update_interval(&tmp112, TEMPERATURE_UPDATE_SERVICE_INTERVAL);

    // Initialize button
    twr_button_init(&button, TWR_GPIO_BUTTON, TWR_GPIO_PULL_DOWN,0);
    twr_button_set_event_handler(&button, button_event_handler, NULL);

    twr_module_relay_init(&relay, TWR_MODULE_RELAY_I2C_ADDRESS_DEFAULT);
    twr_module_relay_set_state(&relay, false);

    twr_module_battery_init();
    twr_module_battery_set_event_handler(battery_event_handler, NULL);
    twr_module_battery_set_update_interval(BATTERY_UPDATE_INTERVAL);

    // Initialize radio
    twr_radio_init(TWR_RADIO_MODE_NODE_SLEEPING);
    twr_radio_set_subs((twr_radio_sub_t *) subs, sizeof(subs)/sizeof(twr_radio_sub_t));
    twr_radio_set_rx_timeout_for_sleeping_node(2000);

    // Send radio pairing request
    twr_radio_pairing_request("boiler-controller", FW_VERSION);
    twr_scheduler_register(switch_to_normal_mode_task, NULL, SERVICE_INTERVAL_INTERVAL);

    switchOffRelayTaskId = twr_scheduler_register(turn_off_relay_task, NULL, 0);
}

