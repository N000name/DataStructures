// src/bst.cpp - 普通二叉搜索树（按车次编号插入、查找、销毁）

#include "railsys.hpp"

#include <cstdio>
#include <cstdlib>
#include <cstring>

struct BstNode {
    char id[16];
    BstNode *left;
    BstNode *right;
};

// 初始化空树。
void bst_init(BstTree *tree)
{
    if (tree != nullptr) {
        tree->root = nullptr;
    }
}

// 创建并初始化一个节点，失败返回 nullptr。
static BstNode *bst_node_new(const char *id)
{
    BstNode *node = (BstNode *)malloc(sizeof(BstNode));

    if (node == nullptr) {
        return nullptr;
    }
    memset(node, 0, sizeof(*node));
    snprintf(node->id, sizeof(node->id), "%s", id);
    return node;
}

// 按编号插入节点：1 成功，0 重复，-1 参数或内存错误。
int bst_insert(BstTree *tree, const char *id)
{
    BstNode *node;
    BstNode *cur;

    if (tree == nullptr || id == nullptr || id[0] == '\0' ||
        strlen(id) >= sizeof(((BstNode *)0)->id)) {
        return -1;
    }
    if (tree->root == nullptr) {
        node = bst_node_new(id);
        if (node == nullptr) {
            return -1;
        }
        tree->root = node;
        return 1;
    }
    cur = tree->root;
    for (;;) {
        int cmp = strcmp(id, cur->id);

        if (cmp == 0) {
            return 0;
        }
        if (cmp < 0) {
            if (cur->left == nullptr) {
                node = bst_node_new(id);
                if (node == nullptr) {
                    return -1;
                }
                cur->left = node;
                return 1;
            }
            cur = cur->left;
        } else {
            if (cur->right == nullptr) {
                node = bst_node_new(id);
                if (node == nullptr) {
                    return -1;
                }
                cur->right = node;
                return 1;
            }
            cur = cur->right;
        }
    }
}

// 查找编号，命中返回节点内编号指针，未命中返回 nullptr。
const char *bst_find(const BstTree *tree, const char *id)
{
    const BstNode *cur;

    if (tree == nullptr || id == nullptr) {
        return nullptr;
    }
    cur = tree->root;
    while (cur != nullptr) {
        int cmp = strcmp(id, cur->id);

        if (cmp == 0) {
            return cur->id;
        }
        cur = cmp < 0 ? cur->left : cur->right;
    }
    return nullptr;
}

// 递归释放左子树、右子树和当前节点。
static void bst_free_node(BstNode *node)
{
    if (node == nullptr) {
        return;
    }
    bst_free_node(node->left);
    bst_free_node(node->right);
    free(node);
}

// 销毁整棵树，可重复调用。
void bst_destroy(BstTree *tree)
{
    if (tree == nullptr) {
        return;
    }
    bst_free_node(tree->root);
    tree->root = nullptr;
}
