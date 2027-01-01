/* That no function of our libraries was forgotten: the address of each one of .claude/tasks/9.1.md, those added since
 * too. It doesn't build or load without one of them. b2h_power_off isn't built yet: 7.31 adds it.
 * test/kernel/library-base2h.c runs it. */
#include "base2h/base2h.h"
#include "res2h/res2h.h"

#define F(name) (void (*)(void))name

static void (*const functions[])(void) = {
    F(res2h_stream_open), F(res2h_stream_close), F(res2h_block_open), F(res2h_block_from_stream),
    F(res2h_block_close), F(res2h_db_open), F(res2h_db_close), F(res2h_get_inherited_stream),
    F(res2h_get_inherited_block), F(res2h_get_inherited_database), F(res2h_stream_read), F(res2h_stream_read_from),
    F(res2h_stream_write), F(res2h_stream_move), F(res2h_block_read), F(res2h_block_write), F(res2h_block_size),
    F(res2h_block_resize), F(res2h_block_map), F(res2h_db_get_type), F(res2h_db_get_bool), F(res2h_db_get_int),
    F(res2h_db_get_decimal), F(res2h_db_get_text), F(res2h_db_get_comment), F(res2h_db_set_null),
    F(res2h_db_set_bool), F(res2h_db_set_int), F(res2h_db_set_decimal), F(res2h_db_set_text), F(res2h_db_set_empty),
    F(res2h_db_set_comment), F(res2h_db_remove), F(res2h_db_move), F(res2h_db_undo), F(res2h_db_keys_start),
    F(res2h_db_keys_next), F(res2h_db_keys_enter), F(res2h_db_keys_end), F(res2h_db_subscribe), F(res2h_move),
    F(res2h_copy), F(res2h_remove), F(res2h_exists), F(res2h_info_at), F(res2h_info), F(res2h_wait), F(res2h_flush),
    F(res2h_lock), F(res2h_unlock), F(res2h_error_text), F(res2h_give), F(res2h_create_stream),
    F(res2h_create_block), F(res2h_create_database), F(b2h_file_info), F(b2h_folder_create), F(b2h_folder_open),
    F(b2h_folder_next), F(b2h_folder_close), F(b2h_link_create), F(b2h_link_target), F(b2h_settings_get_int),
    F(b2h_settings_get_bool), F(b2h_settings_get_decimal), F(b2h_settings_get_text), F(b2h_settings_set_int),
    F(b2h_settings_set_bool), F(b2h_settings_set_decimal), F(b2h_settings_set_text), F(b2h_settings_reset),
    F(b2h_settings_open), F(b2h_program_input), F(b2h_program_output), F(b2h_program_error), F(b2h_program_env),
    F(b2h_program_set_env), F(b2h_program_folder), F(b2h_program_set_folder), F(b2h_program_full_path),
    F(b2h_signal_on), F(b2h_signal_read), F(b2h_signal_handle), F(b2h_signal_send), F(b2h_thread_start),
    F(b2h_thread_wait), F(b2h_lock_create), F(b2h_pipe_create), F(b2h_process_start), F(b2h_process_wait),
    F(b2h_process_wait_change), F(b2h_process_stop), F(b2h_process_end), F(b2h_process_pause),
    F(b2h_process_continue), F(b2h_message_send), F(b2h_message_receive), F(b2h_memory_open),
    F(b2h_process_register), F(b2h_process_shared), F(b2h_pty_create), F(b2h_pty_own), F(b2h_keyboard_open),
    F(b2h_keyboard_read), F(b2h_keyboard_close), F(b2h_keyboard_get_layout), F(b2h_keyboard_set_layout),
    F(b2h_mouse_open), F(b2h_mouse_read), F(b2h_mouse_close), F(b2h_sound_open), F(b2h_sound_write),
    F(b2h_sound_close), F(b2h_sound_notes_open), F(b2h_sound_notes_instrument), F(b2h_sound_notes_play),
    F(b2h_sound_notes_let_go), F(b2h_sound_notes_close), F(b2h_sound_get_volume), F(b2h_sound_set_volume),
    F(b2h_sound_mute), F(b2h_sound_beep), F(b2h_network_connect), F(b2h_network_connect_start), F(b2h_network_take),
    F(b2h_network_send), F(b2h_network_receive), F(b2h_network_info), F(b2h_network_set_option),
    F(b2h_network_end_sending), F(b2h_network_close), F(b2h_network_serve), F(b2h_network_visitor),
    F(b2h_network_serve_end), F(b2h_network_addresses), F(b2h_udp_open), F(b2h_udp_send), F(b2h_udp_receive),
    F(b2h_udp_close), F(b2h_wifi_search_open), F(b2h_wifi_search_list), F(b2h_wifi_search_close), F(b2h_wifi_join),
    F(b2h_wifi_forget), F(b2h_bluetooth_search_open), F(b2h_bluetooth_search_list), F(b2h_bluetooth_search_close),
    F(b2h_bluetooth_pair), F(b2h_bluetooth_pair_next), F(b2h_bluetooth_pair_close), F(b2h_bluetooth_paired),
    F(b2h_bluetooth_forget), F(b2h_bluetooth_radio), F(b2h_clock_get), F(b2h_clock_set), F(b2h_clock_uptime),
    F(b2h_power_restart), F(b2h_random), F(b2h_log),
};

int main(void)
{
    /* Volatile, or else the compiler knows that none is NULL, and needs none of them. */
    for (size_t i = 0; i < sizeof functions / sizeof functions[0]; i++)
        if (!*(void (*const volatile *)(void))&functions[i])
            return (int)i + 1;
    return 0;
}
