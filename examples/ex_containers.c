#include <stdio.h>
#include <string.h>
#define ARENA_IMPLEMENTATION
#include "arena.h"

// ---- a linked list: nodes come from the arena, nothing is ever freed one by one ----
typedef struct ListNode {
    int value;
    struct ListNode *next;
} ListNode;

static int list_push_front(SKArena *a, ListNode **head, int value)
{
    ListNode *n = SK_ARENA_NEW(a, ListNode);
    if (n == NULL) return 0;
    n->value = value;
    n->next = *head;
    *head = n;
    return 1;
}

// ---- a binary search tree of words ----
typedef struct TreeNode {
    const char *word;
    struct TreeNode *left, *right;
} TreeNode;

static int tree_insert(SKArena *a, TreeNode **root, const char *word)
{
    while (*root != NULL) {
        int cmp = strcmp(word, (*root)->word);
        if (cmp == 0) return 1;                      // already there
        root = cmp < 0 ? &(*root)->left : &(*root)->right;
    }
    TreeNode *n = SK_ARENA_NEW(a, TreeNode);
    if (n == NULL) return 0;
    n->word = word;                                  // the caller keeps the string alive
    n->left = n->right = NULL;
    *root = n;
    return 1;
}

static void tree_print(const TreeNode *n)
{
    if (n == NULL) return;
    tree_print(n->left);
    printf(" %s", n->word);
    tree_print(n->right);
}

int main(void)
{
    SKArena *arena = sk_arena_create(1024);
    if (arena == NULL) return 1;

    ListNode *list = NULL;
    for (int i = 1; i <= 5; i++)
        if (!list_push_front(arena, &list, i * 10)) { sk_arena_destroy(arena); return 1; }
    printf("list:");
    for (const ListNode *n = list; n != NULL; n = n->next) printf(" %d", n->value);
    printf("\n");

    const char *words[] = {"pear", "apple", "fig", "banana", "apple", "cherry"};
    TreeNode *root = NULL;
    for (size_t i = 0; i < sizeof words / sizeof words[0]; i++)
        if (!tree_insert(arena, &root, words[i])) { sk_arena_destroy(arena); return 1; }
    printf("tree (sorted, no duplicates):");
    tree_print(root);
    printf("\n");

    sk_arena_destroy(arena);       // the whole list and the whole tree disappear together
    return 0;
}
