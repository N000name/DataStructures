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


// 统计 B 树中关键字总数。
static int btree_count_node(const BTreeNode *node)
{
    int total;
    int i;

    if (node == nullptr) {
        return 0;
    }
    total = node->key_count;
    if (node->is_leaf == 0) {
        for (i = 0; i <= node->key_count; ++i) {
            total += btree_count_node(node->children[i]);
        }
    }
    return total;
}

int btree_count_keys(const BTree *tree)
{
    if (tree == nullptr) {
        return 0;
    }
    return btree_count_node(tree->root);
}

// 以前序遍历将节点写入持久化索引文件。
static int btree_write_node(FILE *file, const BTreeNode *node)
{
    int i;

    if (fprintf(file, "%d %d", node->is_leaf, node->key_count) < 0) {
        return -1;
    }
    for (i = 0; i < node->key_count; ++i) {
        if (fprintf(file, "\t%s", node->keys[i]) < 0) {
            return -1;
        }
    }
    if (fprintf(file, "\n") < 0) {
        return -1;
    }
    if (node->is_leaf == 0) {
        for (i = 0; i <= node->key_count; ++i) {
            if (btree_write_node(file, node->children[i]) != 0) {
                return -1;
            }
        }
    }
    return 0;
}

// 将 B 树保存为持久化索引文件。
int btree_save(const BTree *tree, const char *path, RailsysError *error)
{
    FILE *file;
    int total;

    if (error != nullptr) {
        railsys_error_clear(error);
    }
    if (tree == nullptr || path == nullptr || path[0] == '\0') {
        if (error != nullptr) {
            railsys_error_set(error, "invalid btree save target");
        }
        return -1;
    }
    file = fopen(path, "w");
    if (file == nullptr) {
        if (error != nullptr) {
            railsys_error_set(error, "cannot open btree index file: %s",
                              path);
        }
        return -1;
    }
    total = btree_count_keys(tree);
    if (fprintf(file, "RAILBTR1 %d %d\n", BTREE_ORDER, total) < 0 ||
        (tree->root != nullptr && btree_write_node(file, tree->root) != 0)) {
        fclose(file);
        if (error != nullptr) {
            railsys_error_set(error, "cannot write btree index: %s",
                              path);
        }
        return -1;
    }
    if (fclose(file) != 0) {
        if (error != nullptr) {
            railsys_error_set(error, "cannot close btree index: %s",
                              path);
        }
        return -1;
    }
    return 0;
}

// 从索引文件读取一个节点（先序递归）。
static BTreeNode *btree_read_node(FILE *file, int *read_count,
                                  RailsysError *error)
{
    char line[256];
    char *token;
    int is_leaf;
    int key_count;
    int i;
    BTreeNode *node;

    if (fgets(line, sizeof(line), file) == nullptr) {
        if (error != nullptr) {
            railsys_error_set(error, "truncated btree index file");
        }
        return nullptr;
    }
    token = strtok(line, " \t\r\n");
    if (token == nullptr) {
        if (error != nullptr) {
            railsys_error_set(error, "bad btree index node line");
        }
        return nullptr;
    }
    is_leaf = atoi(token);
    token = strtok(nullptr, " \t\r\n");
    if (token == nullptr) {
        if (error != nullptr) {
            railsys_error_set(error, "bad btree index node line");
        }
        return nullptr;
    }
    key_count = atoi(token);
    if ((is_leaf != 0 && is_leaf != 1) || key_count <= 0 ||
        key_count > BTREE_MAX_KEYS) {
        if (error != nullptr) {
            railsys_error_set(error, "bad btree index node header");
        }
        return nullptr;
    }
    node = btree_node_new(is_leaf);
    if (node == nullptr) {
        if (error != nullptr) {
            railsys_error_set(error, "out of memory loading btree index");
        }
        return nullptr;
    }
    node->key_count = key_count;
    for (i = 0; i < key_count; ++i) {
        token = strtok(nullptr, " \t\r\n");
        if (token == nullptr || strlen(token) >= 16) {
            btree_free_node(node);
            if (error != nullptr) {
                railsys_error_set(error, "bad btree index key");
            }
            return nullptr;
        }
        btree_key_copy(node->keys[i], token);
    }
    *read_count += key_count;
    if (is_leaf == 0) {
        for (i = 0; i <= key_count; ++i) {
            node->children[i] =
                btree_read_node(file, read_count, error);
            if (node->children[i] == nullptr) {
                btree_free_node(node);
                return nullptr;
            }
        }
    }
    return node;
}

// 从持久化索引文件装载 B 树。
int btree_load(BTree *tree, const char *path, RailsysError *error)
{
    FILE *file;
    char header[128];
    char magic[32];
    int order = 0;
    int expected = 0;
    int read_count = 0;
    BTreeNode *root;

    if (error != nullptr) {
        railsys_error_clear(error);
    }
    if (tree == nullptr || path == nullptr || path[0] == '\0') {
        if (error != nullptr) {
            railsys_error_set(error, "invalid btree load source");
        }
        return -1;
    }
    btree_init(tree);
    file = fopen(path, "r");
    if (file == nullptr) {
        if (error != nullptr) {
            railsys_error_set(error, "cannot open btree index file: %s",
                              path);
        }
        return -1;
    }
    if (fgets(header, sizeof(header), file) == nullptr ||
        sscanf(header, "%31s %d %d", magic, &order, &expected) != 3 ||
        strcmp(magic, "RAILBTR1") != 0 || order != BTREE_ORDER ||
        expected < 0) {
        fclose(file);
        if (error != nullptr) {
            railsys_error_set(error, "bad btree index header: %s", path);
        }
        return -1;
    }
    if (expected == 0) {
        if (fclose(file) != 0) {
            if (error != nullptr) {
                railsys_error_set(error, "cannot close btree index: %s",
                                  path);
            }
            return -1;
        }
        return 0;
    }
    root = btree_read_node(file, &read_count, error);
    if (root == nullptr) {
        fclose(file);
        return -1;
    }
    if (fclose(file) != 0) {
        btree_free_node(root);
        if (error != nullptr) {
            railsys_error_set(error, "cannot close btree index: %s",
                              path);
        }
        return -1;
    }
    if (read_count != expected) {
        btree_free_node(root);
        if (error != nullptr) {
            railsys_error_set(error,
                              "btree index key count mismatch: %s", path);
        }
        return -1;
    }
    tree->root = root;
    return 0;
}
