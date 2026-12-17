
#include "./breezy/bz_list.h"

#include <stdlib.h>

#include "./breezy/bz_logger.h"


static void bz_list_link_nodes(struct bz_node *first, struct bz_node *second)
{
	first->next = second;
	second->prev = first;
}

/**
 * Creates and returns a new linked list. The caller is expected to call bz_list_free() when they
 * are finished with the list. Returns a nullptr if the list creation fails for any reason, such as
 * a memory allocation failure.
 */
struct bz_list *bz_list_create()
{
	struct bz_list *list = malloc(sizeof(*list));
	if (!list) {
		bz_error(BZ_LOG_LIST, "Failed to allocate memory creating list.");
		return nullptr;
	}
	list->head = nullptr;
	list->tail = nullptr;
	list->length = 0;
	return list;
}

/**
 * Adds the provided data to the end of the list, returning 0 on success or a negative value on
 * failure.
 */
int bz_list_append(struct bz_list *list, void *data)
{
	if (list == nullptr) {
		bz_error(BZ_LOG_LIST, "Append failed: list was not initialized.");
		return -1;
	}
	struct bz_node *new_node = malloc(sizeof(*new_node));
	if (!new_node) {
		bz_error(BZ_LOG_LIST, "Append failed: new node could not be allocated.");
		return -2;
	}
	new_node->data = data;
	new_node->next = nullptr;
	new_node->prev = list->tail;

	if (list->head == nullptr) {
		list->head = new_node;
		list->tail = new_node;
	} else {
		list->tail->next = new_node;
		list->tail = new_node;
	}
	list->length++;

	return 0;
}
/**
 * Inserts an item after the provided "after_data" in the list. If "after_data" is null, then
 * the new item is inserted at the beginning. If "after_data" cannot be found in the list, the new
 * item is not inserted, and a negative return value is given.
 *
 * A return value of 0 indicates success, and a negative value indicates failure.
 *
 * Return values:
 *   0: Insertion was successful!
 *   -1: Provided list was not initialized
 *   -2: Failed to find "after_data" in the list
 *   -3,-4: Not enough memory to allocate new list node
 */
int bz_list_insert(struct bz_list *list, void *data, void *after_data)
{
	if (list == nullptr) {
		bz_error(BZ_LOG_LIST, "Insertion failed: list was not initialized.");
		return -1;
	}

	// Insert at the beginning if "after_data" is null
	if (after_data == nullptr) {
		// Allocate a new node
		struct bz_node *new_node = malloc(sizeof(*new_node));
		if (!new_node) {
			bz_error(BZ_LOG_LIST, "Insertion failed: new node could not be allocated.");
			return -3;
		}
		new_node->data = data;
		new_node->next = nullptr;
		new_node->prev = nullptr;

		// Update our pointers
		if (list->head == nullptr) {
			// It's an empty list
			list->head = new_node;
			list->tail = new_node;
		} else {
			// There's at least one item already in the list
			list->head->prev = new_node;
			new_node->next = list->head;
			list->head = new_node;
		}

		list->length++;
		return 0; // Success!
	}

	// Iterate over the list, looking for "after_data"
	struct bz_node *curr = list->head;
	while (curr != nullptr) {
		// Not the node we're looking for. Move along.
		if (curr->data != after_data) {
			curr = curr->next;
			continue;
		}

		// Allocate a new node
		struct bz_node *new_node = malloc(sizeof(*new_node));
		if (!new_node) {
			bz_error(BZ_LOG_LIST, "Insertion failed: new node could not be allocated.");
			return -4;
		}
		new_node->data = data;
		new_node->prev = curr;
		new_node->next = curr->next;

		// Update our pointers
		if (curr->next != nullptr) { curr->next->prev = new_node; }
		curr->next = new_node;
		if (list->tail == curr) {
			list->tail = new_node;
		}

		list->length++;
		return 0; // Success!
	}

	// Failed to find after_data in the list.
	return -2;
}

/**
 * Inserts multiple items after the provided "after_data" in the list. If "after_data" is null, then
 * the new items are inserted at the beginning. If "after_data" cannot be found in the list, the new
 * items are not inserted, and a negative return value is given.
 *
 * The original "data_list" is emptied as a result of this operation, but is not freed.
 *
 * A return value of 0 indicates success, and a negative value indicates failure.
 *
 * Return values:
 *   0: Insertion was successful!
 *   -1: Destination list was not initialized
 *   -2: Source list was not initialized
 *   -3: Failed to find "after_data" in the list
 */
int bz_list_insert_list(struct bz_list *list, struct bz_list *data_list, void *after_data)
{
	// Validate parameters
	if (list == nullptr) {
		bz_error(BZ_LOG_LIST, "Insertion failed: list was not initialized.");
		return -1;
	}
	if (data_list == nullptr) {
		bz_error(BZ_LOG_LIST, "Insertion failed: data_list was not initialized.");
		return -2;
	}

	// Nothing to append
	if (data_list->length == 0) {
		goto clear_and_clean_exit;
	}

	// Target list was empty; just replace it (assuming after_data is not set)
	if (list->length == 0 && after_data == nullptr) {
		list->head = data_list->head;
		list->tail = data_list->tail;
		list->length = data_list->length;
		goto clear_and_clean_exit;
	}

	// Insert at the beginning if "after_data" is null
	if (after_data == nullptr) {
		// The last item of data_list needs to point to the first item of list
		bz_list_link_nodes(data_list->tail, list->head);

		// The new head of the list is the start of data_list.
		list->head = data_list->head;
		list->length += data_list->length;

		goto clear_and_clean_exit;
	}

	// Iterate over the list, looking for "after_data"
	struct bz_node *curr = list->head;
	while (curr != nullptr) {
		// Not the node we're looking for. Move along.
		if (curr->data != after_data) {
			curr = curr->next;
			continue;
		}

		struct bz_node *next = curr->next;
		// Link the found node with the start of the data_list.
		bz_list_link_nodes(curr, data_list->head);
		// Link the end of the data_list as appropriate based on if we've reached the end of list.
		if (next == nullptr) { list->tail = data_list->tail; }
		else                 { bz_list_link_nodes(data_list->tail, next); }
		// Update the overall list length
		list->length += data_list->length;

		goto clear_and_clean_exit;
	}

	// Failed to find after_data in the list.
	return -3;

	clear_and_clean_exit:
		// Empty the data list without freeing anything.
		data_list->head = nullptr;
		data_list->tail = nullptr;
		data_list->length = 0;

		return 0; // Success!
}

/**
 * Removes and returns the first item on the list. If the list is uninitialized or empty, nullptr
 * is returned.
 */
void *bz_list_shift(struct bz_list *list)
{
	if (list == nullptr) {
		bz_error(BZ_LOG_LIST, "List shift failed: list was not initialized.");
		return nullptr;
	}
	if (list->length == 0) {
		return nullptr;
	}

	struct bz_node *first = list->head;
	void *data = first->data;

	if (list->length == 1) {
		list->head = nullptr;
		list->tail = nullptr;
		list->length--;
	} else {
		struct bz_node *next = first->next;
		next->prev = nullptr;
		list->head = next;
		list->length--;
	}

	free(first);
	return data;
}

/**
 * Removes and returns the last item on the list. If the list is uninitialized or empty, nullptr
 * is returned.
 */
void *bz_list_pop(struct bz_list *list)
{
	if (list == nullptr) {
		bz_error(BZ_LOG_LIST, "List pop failed: list was not initialized.");
		return nullptr;
	}
	if (list->length == 0) {
		return nullptr;
	}

	struct bz_node *last = list->tail;
	void *data = last->data;

	if (list->length == 1) {
		list->head = nullptr;
		list->tail = nullptr;
		list->length--;
	} else {
		struct bz_node *prev = last->prev;
		prev->next = nullptr;
		list->tail = prev;
		list->length--;
	}

	free(last);
	return data;
}

/**
 * Replaces the first instance of "search_data" in the provided list with "replacement", returning
 * 0 on success or a negative value on failure. If a function is provided for "free_data", then the
 * replaced data will be freed via that function if the replacement occurs.
 *
 * Return values:
 *   0: Replacement was successful!
 *   -1: Provided list was not initialized.
 *   -2: Provided search_data was not found.
 *   -3: Not enough memory to allocate new node.
 */
int bz_list_replace(
	struct bz_list *list,
	void *search_data,
	void *replacement,
	void (*free_data)(void *)
) {
	if (list == nullptr) {
		bz_error(BZ_LOG_LIST, "Remove failed: list was not initialized.");
		return -1;
	}

	// Iterate over the list, looking for "item"
	struct bz_node *prev = nullptr;
	struct bz_node *curr = list->head;
	while (curr != nullptr) {
		// Not the node we're looking for. Move along.
		if (curr->data != search_data) {
			prev = curr;
			curr = curr->next;
			continue;
		}

		// Allocate space for the new node
		struct bz_node *new_node = malloc(sizeof(*new_node));
		if (!new_node) {
			bz_error(BZ_LOG_LIST, "Replacement failed: new node could not be allocated.");
			return -3;
		}
		new_node->data = replacement;
		new_node->next = curr->next;
		new_node->prev = curr->prev;

		// Do the replacement
		if (curr == list->tail) list->tail = new_node;
		else                    curr->next->prev = new_node;
		if (curr == list->head) list->head = new_node;
		else                    prev->next = new_node;

		// Clean up the old node
		if (free_data != nullptr) {
			free_data(curr->data);
		}
		free(curr);

		return 0;
	}

	return -2; // "item" not found.
}

/**
 * Removes first item with matching data. To remove multiple items, use bz_list_filter(). If a
 * value for "free_data" is given, then it will be called and provided with the removed data, which
 * can be useful for freeing up memory.
 *
 * Returns "1" if the item was found and removed, "0" if it wasn't found but there were no failures,
 * or a negative value on failure.
 */
int bz_list_remove(struct bz_list *list, void *data, void (*free_data)(void *))
{
	if (list == nullptr) {
		bz_error(BZ_LOG_LIST, "Remove failed: list was not initialized.");
		return -1;
	}

	// Empty list.
	if (list->head == nullptr) {
		return 0;
	}
	// One item...
	if (list->head->next == nullptr) {
		// ...and it's a match!
		if (list->head->data == data) {
			if (free_data != nullptr) {
				free_data(list->head->data);
			}
			free(list->head);
			list->head = nullptr;
			list->tail = nullptr;
			list->length--;
			return 1;
		}
		return 0;
	}
	// First item matches...
	if (list->head->data == data) {
		struct bz_node *next = list->head->next;
		next->prev = nullptr;

		if (free_data != nullptr) {
			free_data(list->head->data);
		}
		free(list->head);

		list->head = next;
		list->length--;
		return 1;
	}

	// Loop through list, removing the first match as needed.
	struct bz_node *prev = list->head;
	struct bz_node *curr = prev->next;
	while (curr != nullptr) {
		if (curr->data != data) {
			// Advance the pointers
			prev = curr;
			curr = curr->next;
			continue;
		}

		// Remove current from the list
		list->length--;
		prev->next = curr->next;
		if (prev->next != nullptr) prev->next->prev = prev;
		// ...and update the list's tail if needed.
		if (list->tail == curr) {
			list->tail = prev;
			prev->next = nullptr;
		}

		// Free current's data
		if (free_data != nullptr) {
			free_data(curr->data);
		}
		free(curr);

		return 1;
	}

	return 0;
}

/**
 * Removes items from the provided list that don't pass the "item_matches" function, while keeping
 * the items that do pass. Each item, as well as "match_data", are provided to the matching
 * function. If a value is given for "free_data", then it will be called with the data for each
 * removed item.
 *
 * Returns an integer representing the number of removed items, or a negative value if there were
 * errors.
 */
int bz_list_filter(
	struct bz_list *list,
	void *match_data,
	bool (*item_matches)(void *, void *),
	void (*free_data)(void *)
) {
	if (list == nullptr) {
		bz_error(BZ_LOG_LIST, "Filter failed: list was not initialized.");
		return -1;
	}

	int removed_items = 0;

	struct bz_node *prev = nullptr;
	struct bz_node *curr = list->head;
	while (curr != nullptr) {
		struct bz_node *next = curr->next;

		if (item_matches(curr->data, match_data)) {
			// "prev" only stores the last *non-removed* result
			prev = curr;
		} else {
			// Item didn't pass the test, so remove it.
			list->length--;
			removed_items++;

			// Update pointers
			if (list->head == curr) { list->head = next; }
			if (list->tail == curr) { list->tail = prev; }
			if (prev != nullptr)    { prev->next = next; }
			if (next != nullptr)    { next->prev = prev; }

			// Free up memory
			if (free_data != nullptr) {
				free_data(curr->data);
			}
			free(curr);
		}

		curr = next;
	}

	return removed_items;
}

/**
 * Removes all data from the provided list, and resets its length to 0. If a value is given for
 * "free_data", then it will be called with the data for each removed item.
 */
void bz_list_clear(struct bz_list *list, void (*free_data)(void *))
{
	if (list == nullptr) {
		bz_warn(BZ_LOG_LIST, "List clearing failed: list was not initialized.");
		return;
	}
	struct bz_node *next = list->head;
	while (next != nullptr) {
		struct bz_node *current = next;
		next = current->next;
		if (free_data != nullptr) {
			free_data(current->data);
		}
		free(current);
	}
	list->length = 0;
	list->head = nullptr;
	list->tail = nullptr;
}

/**
 * Clears and then frees the provided list. If a value is given for "free_data", then it will be
 * called with the data for each removed item.
 *
 * The provided list should not be used after calling this function.
 */
void bz_list_free(struct bz_list *list, void (*free_data)(void *))
{
	if (list == nullptr) {
		bz_warn(BZ_LOG_LIST, "List freeing failed: list was not initialized.");
		return;
	}
	bz_list_clear(list, free_data);
	free(list);
}

/**
 * Finds and returns the data for the first item in the list which matches "match_data", as
 * determined by "item_matches". The match function takes a pointer to an item as the first
 * parameter, and "match_data" as the second.
 *
 * Returns nullptr if the list is either not initialized, or if no matching nodes were found.
 */
void *bz_list_find(struct bz_list *list, void *match_data, bool (*item_matches)(void *, void *))
{
	if (list == nullptr) {
		bz_warn(BZ_LOG_LIST, "Find failed: list was not initialized.");
		return nullptr;
	}

	struct bz_node *node = list->head;
	while (node != nullptr) {
		if (item_matches(node->data, match_data)) {
			return node->data;
		}
		node = node->next;
	}

	// Match not found
	return nullptr;
}

bool bz_list_contains(struct bz_list *list, void *match_data)
{
	if (list == nullptr) {
		bz_warn(BZ_LOG_LIST, "Contains failed: list was not initialized.");
		return false;
	}

	struct bz_node *node = list->head;
	while (node != nullptr) {
		if (node->data == match_data) {
			return true;
		}
		node = node->next;
	}
	return false;
}

/**
 * Not very efficient or intended for production use, but a helpful utility for debugging or testing.
 *
 * Returns the index of the given item in the list, or -1 if not found.
 */
int bz_list_get_index(struct bz_list *list, void *item)
{
	if (list == nullptr) {
		return -1;
	}

	int index = 0;
	void *data; bz_list_foreach(data, list) {
		if (data == item) return index;
		index++;
	}

	return -1;
}

/**
 * Returns a neighbor of item, prioritized in the following order:
 *   1. The node that comes BEFORE the item (if present)
 *   2. The node that comes AFTER the item (if present)
 *   3. nullptr
 */
void *bz_list_get_neighbor(struct bz_list *list, void *item)
{
	if (list == nullptr) {
		bz_warn(BZ_LOG_LIST, "Get neighbor failed: list was not initialized.");
		return nullptr;
	}

	if (list->head == nullptr) {
		return nullptr;
	}

	// "item" is first in the list
	if (list->head->data == item) {
		return (list->head->next == nullptr)
			? nullptr
			: list->head->next->data;
	}

	// Search for "item", keeping track of the previous node to return.
	struct bz_node *prev = list->head;
	struct bz_node *curr = prev->next;
	while (curr != nullptr) {
		if (curr->data == item) {
			return prev->data;
		}

		// Advance the loop
		prev = curr;
		curr = curr->next;
	}

	// Match not found.
	return nullptr;
}

/**
 * Returns the item that comes before "item" in list. If "item" is the first item in the list, or
 * "item" is not found, returns nullptr.
 */
void *bz_list_get_item_before(struct bz_list *list, void *item)
{
	if (list == nullptr) {
		bz_warn(BZ_LOG_LIST, "Get item before failed: list was not initialized.");
		return nullptr;
	}

	if (list->head == nullptr) {
		return nullptr;
	}

	// "item" is first in the list
	if (list->head->data == item) {
		return nullptr;
	}

	// Search for "item", keeping track of the previous node to return.
	struct bz_node *prev = list->head;
	struct bz_node *curr = prev->next;
	while (curr != nullptr) {
		if (curr->data == item) {
			return prev->data;
		}

		// Advance the loop
		prev = curr;
		curr = curr->next;
	}

	// Match not found.
	return nullptr;
}

/**
 * Returns the item that comes after "item" in list. If "item" is the last item in the list, or
 * "item" is not found, returns nullptr.
 */
void *bz_list_get_item_after(struct bz_list *list, void *item)
{
	if (list == nullptr) {
		bz_warn(BZ_LOG_LIST, "Get item after failed: list was not initialized.");
		return nullptr;
	}

	if (list->head == nullptr) {
		return nullptr;
	}

	// Search for "item"
	struct bz_node *curr = list->head;
	while (curr != nullptr) {
		if (curr->data == item) {
			return curr->next != nullptr ? curr->next->data : nullptr;
		}
		curr = curr->next;
	}

	// Match not found.
	return nullptr;
}

/**
 * Moves all items from list_src to the end of list_dest. After this call, list_src will be an
 * empty list. If either list is null, a value of -1 will be returned. Otherwise, the number of
 * moved items will be returned.
 */
int bz_list_move_to_end(struct bz_list *list_src, struct bz_list *list_dest)
{
	// Validation checks
	if (list_dest == nullptr) {
		bz_warn(BZ_LOG_LIST, "Move to end failed: destination list was not initialized.");
		return -1;
	}
	if (list_src == nullptr) {
		bz_warn(BZ_LOG_LIST, "Move to end failed: source list was not initialized.");
		return -1;
	}

	// Base cases for simpler logic
	if (list_src->length == 0) {
		return 0; // nothing to do
	}
	if (list_dest->length == 0) {
		list_dest->head = list_src->head;
		list_dest->tail = list_src->tail;
		list_dest->length = list_src->length;
		list_src->head = nullptr;
		list_src->tail = nullptr;
		list_src->length = 0;
		return list_dest->length;
	}

	// Move the values simply by updating the head/tail pointers
	int moved_items = list_src->length;
	// Update dest list
	list_dest->tail->next = list_src->head;
	list_dest->tail->next->prev = list_dest->tail;
	list_dest->tail = list_src->tail;
	list_dest->length += list_src->length;
	// Clear src list
	list_src->head = nullptr;
	list_src->tail = nullptr;
	list_src->length = 0;
	return moved_items;
}

/**
 * Searches for and moves the first instance of "data" to the end of the list.
 *   If the list is unchanged, returns 0.
 *   If the list is moved, returns 1.
 *   If the list is not initialized, returns -1.
 *   If the item is not found, returns -2.
 */
int bz_list_move_item_to_end(struct bz_list *list, void *data)
{
	if (list == nullptr) {
		bz_warn(BZ_LOG_LIST, "Move item to end failed: list was not initialized.");
		return -1;
	}

	// Base case - empty list guarantees the item will not be found.
	if (list->length == 0) {
		return -2;
	}

	// Base case - already the last item.
	if (list->tail->data == data) {
		return 0;
	}

	// Weird case - it's the first item
	// (...and there's at least one item after it since it's not also the last).
	struct bz_node *curr = list->head;
	if (curr->data == data) {
		list->head = curr->next; // Update the list head
		list->head->prev = nullptr;
		curr->prev = list->tail; // Update the "curr" node
		curr->next = nullptr;    // Update the "curr" node
		list->tail->next = curr; // Update the last node
		list->tail = curr;       // Update the list tail
		return 1;
	}

	// Search for "item", keeping track of the previous node to return.
	struct bz_node *prev = curr;
	curr = prev->next;
	while (curr != nullptr) {
		// Did we find a match?
		if (curr->data == data) {
			// Remove "curr" from it's current spot
			prev->next = curr->next;
			curr->next->prev = prev;
			// Update our "curr" node pointers
			curr->prev = list->tail;
			curr->next = nullptr;
			// Update the end of the list
			list->tail->next = curr;
			list->tail = curr;
			return 1;
		}

		// Advance the loop
		prev = curr;
		curr = prev->next;
	}

	return -2;
}

// TODO-dl14: Test this
int bz_list_swap_items(struct bz_list *list, void *item1, void *item2)
{
	// Uninitialized list.
	if (list == nullptr) {
		bz_warn(BZ_LOG_LIST, "Swap list items failed: list was not initialized.");
		return -1;
	}

	// Not enough items in the list for it to contain two items.
	if (list->length < 2) {
		return -2;
	}

	// No point in swapping something with itself. Counting this as a failure for "misuse".
	if (item1 == item2) {
		bz_warn(BZ_LOG_LIST, "Swap list items noop: provided items were equal.");
		return -3;
	}

	// Locate our two nodes
	struct bz_node *node1 = nullptr;
	struct bz_node *node2 = nullptr;
	struct bz_node *curr = list->head;
	while (curr != nullptr) {
		if (curr->data == item1) { node1 = curr; }
		if (curr->data == item2) { node2 = curr; }
		curr = curr->next;
	}
	if (node1 == nullptr) {
		bz_warn(BZ_LOG_LIST, "Unable to find item1 in the provided list.");
		return -4;
	}
	if (node2 == nullptr) {
		bz_warn(BZ_LOG_LIST, "Unable to find item2 in the provided list.");
		return -5;
	}

	// Swap! No need to muck around with the pointers - just change the data references.
	node1->data = item2;
	node2->data = item1;

	return 0;
}

/**
 * Creates a duplicate of the provided list. The data for each element is provided to "clone_data",
 * and its returned value is used as the data for the new list. If clone_data is null, a shallow
 * clone is performed.
 *
 * The original list is unchanged.
 */
struct bz_list *bz_list_clone(struct bz_list *list, void *(*clone_data)(void *))
{
	// Base case - source list is null.
	if (list == nullptr) { return nullptr; }

	// Create the new list
	struct bz_list *new_list = bz_list_create();
	if (new_list == nullptr) {
		bz_error(BZ_LOG_LIST, "Failed to allocate memory duplicating list.");
		return nullptr;
	}

	// Clone each item from the source list into the new list.
	struct bz_node *current = list->head;
	while (current != nullptr) {
		void *cloned_data = clone_data == nullptr ? current->data : clone_data(current->data);
		if (bz_list_append(new_list, cloned_data) != 0) {
			goto append_failure;
		}
		current = current->next;
	}

	return new_list;

append_failure:
	bz_error(BZ_LOG_LIST, "Failed to duplicate items into target list.");
	bz_list_free(new_list, free);
	return nullptr;
}