// src/kmp.cpp - KMP 字符串匹配（支持 UTF-8 中文关键词）

#include "railsys.hpp"

#include <climits>
#include <cstdlib>
#include <cstring>

// 计算模式串的 next 数组（最长相等前后缀长度）。
static void kmp_build_next(const char *pattern, size_t length, int *next)
{
    size_t i;
    size_t j = 0;

    next[0] = 0;
    for (i = 1; i < length; ++i) {
        while (j > 0 && pattern[i] != pattern[j]) {
            j = (size_t)next[j - 1];
        }
        if (pattern[i] == pattern[j]) {
            ++j;
        }
        next[i] = (int)j;
    }
}

// 在主串中查找模式串首次出现的位置（字节下标）。
int kmp_search(const char *text, const char *pattern)
{
    size_t text_len;
    size_t pattern_len;
    size_t i;
    size_t j = 0;
    int *next;

    if (text == nullptr || pattern == nullptr) {
        return -1;
    }
    pattern_len = strlen(pattern);
    if (pattern_len == 0) {
        return 0;
    }
    text_len = strlen(text);
    if (text_len < pattern_len) {
        return -1;
    }
    next = (int *)malloc(pattern_len * sizeof(int));
    if (next == nullptr) {
        return -1;
    }
    kmp_build_next(pattern, pattern_len, next);
    for (i = 0; i < text_len; ++i) {
        while (j > 0 && text[i] != pattern[j]) {
            j = (size_t)next[j - 1];
        }
        if (text[i] == pattern[j]) {
            ++j;
            if (j == pattern_len) {
                size_t pos = i + 1 - pattern_len;

                free(next);
                if (pos > (size_t)INT_MAX) {
                    return -1;
                }
                return (int)pos;
            }
        }
    }
    free(next);
    return -1;
}
