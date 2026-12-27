/* SPDX-License-Identifier: GPL-3.0-or-later */
#include <tam_jtree.h>

#include <assert.h>
#include <math.h>
#include <string.h>

int main(void)
{
	const char document[] = "{\"first\":1,\"nested\":[null,\"a\\u0000b\"],\"first\":2}";
	tam_jtree *root = tam_jtree_parse_n(document, sizeof document - 1, 0);
	assert(root && tam_jtree_object_length(root) == 2);
	assert(tam_jtree_get_int(tam_jtree_object_get(root, "first")) == 2);
	tam_jtree *array = tam_jtree_object_get(root, "nested");
	assert(tam_jtree_array_length(array) == 2);
	assert(tam_jtree_is_type(tam_jtree_array_get_idx(array, 0), TAM_JTREE_NULL));
	tam_jtree *text = tam_jtree_array_get_idx(array, 1);
	assert(tam_jtree_get_string_len(text) == 3);
	assert(!memcmp(tam_jtree_get_string(text), "a\0b", 3));

	tam_jtree *copy = tam_jtree_clone(root);
	assert(copy && tam_jtree_equal(root, copy));
	const char *formatted = tam_jtree_format(copy, TAM_JTREE_COMPACT);
	assert(formatted && !strcmp(formatted, "{\"first\":2,\"nested\":[null,\"a\\u0000b\"]}"));
	assert(tam_jtree_object_add(copy, "last", tam_jtree_new_double(2.0)) == 0);
	tam_jtree_object_del(copy, "first");
	assert(!tam_jtree_object_get(copy, "first"));
	assert(tam_jtree_is_type(tam_jtree_object_get(copy, "last"), TAM_JTREE_DOUBLE));
	assert(tam_jtree_get_double(tam_jtree_object_get(copy, "last")) == 2.0);
	assert(tam_jtree_array_length(tam_jtree_object_get(copy, "nested")) == 2);
	tam_jtree_put(copy);
	tam_jtree_put(root);

	assert(!tam_jtree_parse_n(document, sizeof document - 1, 1));
	assert(!tam_jtree_parse("{} extra"));
	assert(!tam_jtree_parse("{\"key\\u0000suffix\":true}"));
	assert(!tam_jtree_parse("[\"\xff\"]"));
	assert(!tam_jtree_parse("[1,]"));

	tam_jtree *large = tam_jtree_parse("1e999");
	assert(large && isinf(tam_jtree_get_double(large)));
	assert(!strcmp(tam_jtree_format(large, TAM_JTREE_COMPACT), "1e999"));
	tam_jtree_put(large);
	return 0;
}
