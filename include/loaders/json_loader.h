#ifndef JSON_LOADER_H
#define JSON_LOADER_H

#include <containers/hashtable.h>
#include <strings/path.h>
#include <strings/string.h>

typedef enum json_value_type {
	JSON_VALUE_NUMBER,
	JSON_VALUE_STRING,
	JSON_VALUE_BOOLEAN,
	JSON_VALUE_NULL,
	JSON_VALUE_ARRAY,
	JSON_VALUE_OBJECT,
} json_value_type;

typedef struct json_node json_node;
ARRAY_DEFINE_TYPE(json_value_type, json_value_type_array)

typedef struct json_array_elem {
	uint64_t index;
	json_node* node;
	struct json_array_elem* next;
} json_array_elem;

typedef struct json_array {
	uint64_t size;
	json_array_elem* first;
} json_array;

// Regular node + its key
typedef struct json_object_elem {
	string key;
	json_node* node;
} json_object_elem;

HASHTABLE_DEFINE_PTR_TYPE(json_object_elem, json_node_table)

typedef struct json_object {
	uint64_t size;
	json_node_table nodes; // Hashtable of key-value pairs
} json_object;

typedef struct json_node {
	json_value_type value_type;
	union {
		double number;
		string string;
		bool boolean;
		json_array array;
		json_object object;
	} value;
} json_node;

/**
 * @brief Load a json file from disk
 *
 * @param arena The arena to allocate result onto
 * @param scratch Scratch arena
 * @param filename Path of json file
 * @return json_node object with all keys loaded, or NULL on failure.
 */
LIB_EXPORT json_node* load_json(arena_t* arena, arena_t* scratch,
								path filename);

/*
 * == Parsing utils ==
 */
typedef enum json_get_result {
	JSON_GET_ABSENT,	// No elem for key
	JSON_GET_VALID,		// All good
	JSON_GET_BAD_TYPE,	// Elem present but bad type
	JSON_GET_BAD_VALUE, // Elem present but bad value
} json_get_result;

LIB_EXPORT json_get_result json_get_number(json_object obj, double* out,
										   string key);

LIB_EXPORT json_get_result json_get_number_check(json_object obj, double* out,
												 string key, double min,
												 double max);

LIB_EXPORT json_get_result json_get_string(json_object obj, string* out,
										   string key);

LIB_EXPORT json_get_result json_get_string_check(json_object obj, string* out,
												 string key, uint64_t min_len,
												 uint64_t max_len);

LIB_EXPORT json_get_result json_get_array(json_object obj, json_array* out,
										  string key);

LIB_EXPORT json_get_result json_get_object(json_object obj, json_object* out,
										   string key);

#endif // !JSON_LOADER_H
