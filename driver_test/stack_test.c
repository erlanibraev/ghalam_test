/*
 * Простой пользовательский тест для /dev/stackdev.
 *
 * Сборка: gcc -Wall -O2 -o stack_test stack_test.c
 * Запуск: sudo ./stack_test
 */

#include <stdio.h>
#include <stdlib.h>
#include <errno.h>
#include <fcntl.h>
#include <unistd.h>
#include <string.h>

#define DEV_PATH "/dev/stackdev"
#define STACK_MAX 16

static int push(int fd, int v)
{
    ssize_t n = write(fd, &v, sizeof(v));
    if (n < 0) {
        fprintf(stderr, "push(%d) failed: %s\n", v, strerror(errno));
        return -1;
    }
    printf("push(%d) ok\n", v);
    return 0;
}

static int pop(int fd, int *out)
{
    ssize_t n = read(fd, out, sizeof(*out));
    if (n < 0) {
        fprintf(stderr, "pop failed: %s\n", strerror(errno));
        return -1;
    }
    printf("pop -> %d\n", *out);
    return 0;
}

int main(void)
{
    int fd = open(DEV_PATH, O_RDWR);
    if (fd < 0) {
        perror("open " DEV_PATH);
        return 1;
    }

    /* 1. Pop из пустого стека -> ожидаем EINVAL */
    printf("== test: pop из пустого стека ==\n");
    int v;
    if (read(fd, &v, sizeof(v)) < 0)
        printf("ожидаемая ошибка: %s (errno=%d)\n", strerror(errno), errno);

    /* 2. Push 16 элементов */
    printf("\n== test: заполняем стек 16 элементами ==\n");
    for (int i = 1; i <= STACK_MAX; i++)
        push(fd, i * 10);

    /* 3. 17-й push -> ожидаем ENOMEM */
    printf("\n== test: push в полный стек ==\n");
    if (write(fd, &(int){999}, sizeof(int)) < 0)
        printf("ожидаемая ошибка: %s (errno=%d)\n", strerror(errno), errno);

    /* 4. Pop всех элементов в LIFO порядке */
    printf("\n== test: pop всех элементов ==\n");
    for (int i = 0; i < STACK_MAX; i++)
        pop(fd, &v);

    /* 5. Ещё один pop -> EINVAL */
    printf("\n== test: pop из снова пустого стека ==\n");
    if (read(fd, &v, sizeof(v)) < 0)
        printf("ожидаемая ошибка: %s (errno=%d)\n", strerror(errno), errno);

    close(fd);
    return 0;
}
