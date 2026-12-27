/* SPDX-License-Identifier: GPL-3.0-or-later */
#ifndef DOCK_CLOCK_PRIVATE_H
#define DOCK_CLOCK_PRIVATE_H

#include "calendar-widget.h"
#include "dock-util.h"
#include <tam.h>

static const char *const weekdays[] = {
	"Monday", "Tuesday", "Wednesday", "Thursday", "Friday", "Saturday", "Sunday"
};

/* Internal clock and calendar helpers. Cache data is borrowed. */
tam_jtree *clock_cached_events(void);
const char *clock_local_ics(void);
void clock_refetch_agenda(void);
void clock_refresh_on_open(void);
void calendar_refresh(void);
void calendar_stop(void);
bool clock_offline(void);
char *clock_plugin_helper(const char *name);
char *clock_tam_helper(const char *command);
char **clock_closed_environment(const char *const keys[]);
tam_exec_proc_t *clock_run(const char *const env_keys[], const char *const args[],
	int deadline, tam_exec_done_fn done, void *data);
void clock_finish_job(tam_exec_proc_t **job);

static inline tam_jtree *member(tam_jtree *obj, const char *key)
{
	tam_jtree *value = NULL;
	tam_jtree_object_get_ex(obj, key, &value);
	return value;
}

static inline const char *string(tam_jtree *obj, const char *key, const char *fallback)
{
	tam_jtree *value = member(obj, key);
	if (!tam_jtree_is_type(value, TAM_JTREE_STRING) ||
	    (size_t)tam_jtree_get_string_len(value) > 4096)
		return fallback;
	const char *str = tam_jtree_get_string(value);
	return strlen(str) == (size_t)tam_jtree_get_string_len(value) ? str : fallback;
}

static inline size_t event_count(tam_jtree *events)
{
	return tam_jtree_is_type(events, TAM_JTREE_ARRAY) ?
		MIN(tam_jtree_array_length(events), 5000) : 0;
}

static inline atom_widget *button_add(atom_widget *parent, const char *text, atom_cb action, void *data)
{
	return dock_button_add(parent, text, action, data);
}

#endif
