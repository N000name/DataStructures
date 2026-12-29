// src/btree.cpp - 固定 4 阶 B 树（插入、节点分裂、查找、销毁）

#include "railsys.hpp"

#include <cstdio>
#include <cstdlib>
#include <cstring>

struct BTreeNode {
    int is_leaf;
    int key_count;
    char keys[BTREE_MAX_KEYS][16];
    BTreeNode *children[BTREE_ORDER];
};

// 复制定长关键字（支持源与目标重叠时的安全移动）。
static void btree_key_copy(char *dest, const char *src)
{
    size_t len = strlen(src);

    if (len >= 16) {
        len = 15;
    }
    memmove(dest, src, len);
    dest[len] = '\0';
}

// 初始化空 B 树。
void btree_init(BTree *tree)
{
    if (tree != nullptr) {
        tree->root = nullptr;
    }
}

// 分配并初始化节点，失败返回 nullptr。
static BTreeNode *btree_node_new(int is_leaf)
{
    BTreeNode *node = (BTreeNode *)malloc(sizeof(BTreeNode));

    if (node == nullptr) {
        return nullptr;
    }
    memset(node, 0, sizeof(*node));
    node->is_leaf = is_leaf;
    return node;
}

// 分裂满子节点 child，将中间关键字提升到 parent 的 index 位置。
static int btree_split_child(BTreeNode *parent, int index,
                             BTreeNode *child)
{
    int half = BTREE_ORDER / 2;
    int right_count = BTREE_MAX_KEYS - half;
    BTreeNode *right = btree_node_new(child->is_leaf);
    int j;

    if (right == nullptr) {
        return -1;
    }
    right->key_count = right_count;
    for (j = 0; j < right_count; ++j) {
        btree_key_copy(right->keys[j], child->keys[j + half]);
    }
    if (child->is_leaf == 0) {
        for (j = 0; j < right_count + 1; ++j) {
            right->children[j] = child->children[j + half];
            child->children[j + half] = nullptr;
        }
    }
    child->key_count = half - 1;
    for (j = parent->key_count; j > index; --j) {
        btree_key_copy(parent->keys[j], parent->keys[j - 1]);
        parent->children[j + 1] = parent->children[j];
    }
    btree_key_copy(parent->keys[index], child->keys[half - 1]);
    parent->children[index + 1] = right;
    ++parent->key_count;
    return 0;
}

// 向非满节点递归插入唯一关键字；返回 1 成功、-1 内存失败。
static int btree_insert_nonfull(BTreeNode *node, const char *id)
{
    int pos;

    if (node->is_leaf != 0) {
        pos = node->key_count;
        while (pos > 0 && strcmp(id, node->keys[pos - 1]) < 0) {
            btree_key_copy(node->keys[pos], node->keys[pos - 1]);
            --pos;
        }
        btree_key_copy(node->keys[pos], id);
        ++node->key_count;
        return 1;
    }
    pos = node->key_count;
    while (pos > 0 && strcmp(id, node->keys[pos - 1]) < 0) {
        --pos;
    }
    if (node->children[pos]->key_count == BTREE_MAX_KEYS) {
        if (btree_split_child(node, pos, node->children[pos]) != 0) {
            return -1;
        }
        if (strcmp(id, node->keys[pos]) > 0) {
            ++pos;
        }
    }
    return btree_insert_nonfull(node->children[pos], id);
}

// 查找编号，命中返回节点内关键字指针，未命中返回 nullptr。
const char *btree_find(const BTree *tree, const char *id)
{
    const BTreeNode *node;

    if (tree == nullptr || id == nullptr) {
        return nullptr;
    }
    node = tree->root;
    while (node != nullptr) {
        int i;
        int child = -1;

        for (i = 0; i < node->key_count; ++i) {
            int cmp = strcmp(id, node->keys[i]);

            if (cmp == 0) {
                return node->keys[i];
            }
            if (cmp < 0) {
                child = i;
                break;
            }
        }
        if (node->is_leaf != 0) {
            return nullptr;
        }
        if (child < 0) {
            child = node->key_count;
        }
        node = node->children[child];
    }
    return nullptr;
}

// 按编号插入：1 成功，0 重复，-1 参数或内存错误。
int btree_insert(BTree *tree, const char *id)
{
    BTreeNode *root;

    if (tree == nullptr || id == nullptr || id[0] == '\0' ||
        strlen(id) >= sizeof(((BTreeNode *)0)->keys[0])) {
        return -1;
    }
    if (btree_find(tree, id) != nullptr) {
        return 0;
    }
    if (tree->root == nullptr) {
        root = btree_node_new(1);
        if (root == nullptr) {
            return -1;
        }
        btree_key_copy(root->keys[0], id);
        root->key_count = 1;
        tree->root = root;
        return 1;
    }
    if (tree->root->key_count == BTREE_MAX_KEYS) {
        BTreeNode *new_root = btree_node_new(0);

        if (new_root == nullptr) {
            return -1;
        }
        new_root->children[0] = tree->root;
        if (btree_split_child(new_root, 0, tree->root) != 0) {
            free(new_root);
            return -1;
        }
        tree->root = new_root;
    }
    return btree_insert_nonfull(tree->root, id);
}

// 递归释放节点及其子树。
static void btree_free_node(BTreeNode *node)
{
    int i;

    if (node == nullptr) {
        return;
    }
    if (node->is_leaf == 0) {
        for (i = 0; i <= node->key_count; ++i) {
            btree_free_node(node->children[i]);
        }
    }
    free(node);
}

// 销毁整棵 B 树，可重复调用。
void btree_destroy(BTree *tree)
{
    if (tree == nullptr) {
        return;
    }
    btree_free_node(tree->root);
    tree->root = nullptr;
}
