#include "app_health.h"
#include <assert.h>
#include <stdio.h>
#include <string.h>

uint32_t mock_mask;
volatile uint32_t mock_rcu_rstsck;
static app_modbus_stats_t mock_stats;
static unsigned clear_faults_calls, clear_stats_calls, reset_flags_cleared;

void rcu_all_reset_flag_clear(void)
{
    ++reset_flags_cleared;
    mock_rcu_rstsck = 0U;
}

void app_modbus_get_stats(app_modbus_stats_t *stats)
{
    if(stats != NULL) {
        *stats = mock_stats;
    }
}

void app_modbus_clear_faults(void)
{
    ++clear_faults_calls;
    mock_stats.faults = 0U;
}

void app_modbus_clear_stats(void)
{
    ++clear_stats_calls;
    memset(&mock_stats, 0, sizeof(mock_stats));
}

int main(void)
{
    mock_rcu_rstsck = RCU_RSTSCK_PORRSTF | RCU_RSTSCK_FWDGTRSTF;
    app_health_init();
    assert(g_app_health.magic == APP_HEALTH_MAGIC);
    assert(g_app_health.version == APP_HEALTH_VERSION);
    assert(g_app_health.size == sizeof(app_health_t));
    assert(g_app_health.reset_flags == (RCU_RSTSCK_PORRSTF | RCU_RSTSCK_FWDGTRSTF));
    assert(reset_flags_cleared == 1U && mock_rcu_rstsck == 0U);

    app_health_set_startup(APP_HEALTH_STARTUP_RUNNING);
    mock_stats.requests = 7U;
    app_health_poll(0U);
    assert(g_app_health.startup_status == APP_HEALTH_STARTUP_RUNNING);
    assert(g_app_health.loop_count == 1U && g_app_health.modbus.requests == 7U);

    mock_stats.requests = 8U;
    app_health_poll(99U);
    assert(g_app_health.modbus.requests == 7U);
    app_health_poll(100U);
    assert(g_app_health.modbus.requests == 8U);

    mock_stats.faults = APP_MODBUS_FAULT_RX;
    g_app_health.command = APP_HEALTH_COMMAND_CLEAR_FAULTS;
    app_health_poll(101U);
    assert(clear_faults_calls == 1U && clear_stats_calls == 0U);
    assert(g_app_health.command == APP_HEALTH_COMMAND_NONE);
    assert(g_app_health.command_result == APP_HEALTH_COMMAND_RESULT_OK);
    assert(g_app_health.modbus.faults == 0U);

    g_app_health.command = APP_HEALTH_COMMAND_CLEAR_STATS;
    app_health_poll(102U);
    assert(clear_stats_calls == 1U && g_app_health.modbus.requests == 0U);

    g_app_health.command = APP_HEALTH_COMMAND_CLEAR_ALL;
    app_health_poll(103U);
    assert(clear_faults_calls == 2U && clear_stats_calls == 2U);

    g_app_health.command = 99U;
    app_health_poll(104U);
    assert(g_app_health.command == APP_HEALTH_COMMAND_NONE);
    assert(g_app_health.command_result == APP_HEALTH_COMMAND_RESULT_INVALID);
    assert(mock_mask == 0U);
    puts("Health diagnostics tests passed");
    return 0;
}
