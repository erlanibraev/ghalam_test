/*
 * Симуляция планировщиков задач в ОС реального времени (RTOS).
 *
 * В программе реализованы два классических алгоритма планирования:
 *   1) Rate Monotonic Scheduling (RMS)   — статические приоритеты,
 *                                          задача с меньшим периодом важнее.
 *   2) Earliest Deadline First (EDF)     — динамические приоритеты,
 *                                          задача с ближайшим дедлайном важнее.
 *
 * Моделируется дискретное время: каждый "тик" = 1 единица времени.
 * Для каждой задачи задаются:
 *   - period   : период (через сколько тиков задача активируется снова)
 *   - exec     : требуемое процессорное время на одну активацию
 *   - deadline : относительный дедлайн (обычно равен периоду)
 *
 * На каждом тике планировщик выбирает ОДНУ задачу для исполнения
 * по правилу соответствующего алгоритма. Если задача не успевает
 * до своего дедлайна — фиксируется промах (MISSED DEADLINE).
 *
 * Сборка:   gcc -std=c11 -O2 -o rtos_sim main.c
 * Запуск:   ./rtos_sim
 */

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define MAX_TASKS      8       /* максимальное число задач */
#define SIM_TIME       20      /* длительность симуляции в тиках */

/* Структура, описывающая периодическую задачу реального времени */
typedef struct {
    const char *name;     /* человекочитаемое имя задачи */
    int period;           /* период активации */
    int exec;             /* требуемое время выполнения за одну активацию */
    int deadline;         /* относительный дедлайн */

    /* Динамические поля, изменяющиеся в ходе симуляции: */
    int remaining;        /* сколько ещё нужно исполнить в текущей активации */
    int abs_deadline;     /* абсолютный дедлайн текущей активации */
    int missed;           /* счётчик пропусков дедлайна */
} Task;

/* Сброс динамического состояния всех задач перед запуском симуляции */
static void reset_tasks(Task *tasks, int n) {
    for (int i = 0; i < n; ++i) {
        tasks[i].remaining    = 0;
        tasks[i].abs_deadline = 0;
        tasks[i].missed       = 0;
    }
}

/*
 * Активация задач на текущем тике.
 * Если t % period == 0 — у задачи начинается новая итерация:
 * заново выставляются remaining и абсолютный дедлайн.
 * Если предыдущая итерация ещё не выполнена — фиксируем пропуск.
 */
static void activate_tasks(Task *tasks, int n, int t) {
    for (int i = 0; i < n; ++i) {
        if (t % tasks[i].period == 0) {
            if (tasks[i].remaining > 0) {
                /* предыдущая активация не завершилась к новому периоду */
                tasks[i].missed++;
                printf("  [t=%2d] !!! %s: пропущен дедлайн предыдущей активации\n",
                       t, tasks[i].name);
            }
            tasks[i].remaining    = tasks[i].exec;
            tasks[i].abs_deadline = t + tasks[i].deadline;
        }
    }
}

/*
 * RMS: выбираем готовую задачу с наименьшим периодом
 * (= наивысшим статическим приоритетом).
 */
static int pick_rms(const Task *tasks, int n) {
    int best = -1;
    for (int i = 0; i < n; ++i) {
        if (tasks[i].remaining <= 0) continue;
        if (best == -1 || tasks[i].period < tasks[best].period) {
            best = i;
        }
    }
    return best;
}

/*
 * EDF: выбираем готовую задачу с наименьшим абсолютным дедлайном.
 */
static int pick_edf(const Task *tasks, int n) {
    int best = -1;
    for (int i = 0; i < n; ++i) {
        if (tasks[i].remaining <= 0) continue;
        if (best == -1 || tasks[i].abs_deadline < tasks[best].abs_deadline) {
            best = i;
        }
    }
    return best;
}

/* Тип указателя на функцию выбора задачи планировщиком */
typedef int (*picker_fn)(const Task *, int);

/* Общий цикл симуляции для произвольного алгоритма планирования */
static void simulate(const char *algo_name, Task *tasks, int n, picker_fn pick) {
    printf("\n========== Симуляция: %s ==========\n", algo_name);
    reset_tasks(tasks, n);

    /* Расчёт суммарной загрузки CPU: U = Σ (Cᵢ / Tᵢ) */
    double utilization = 0.0;
    for (int i = 0; i < n; ++i) {
        utilization += (double)tasks[i].exec / (double)tasks[i].period;
    }
    printf("Загрузка CPU U = %.3f (%.1f%%)\n", utilization, utilization * 100.0);

    for (int t = 0; t < SIM_TIME; ++t) {
        /* 1. Активируем задачи, у которых начался новый период */
        activate_tasks(tasks, n, t);

        /* 2. Планировщик выбирает задачу для исполнения на этом тике */
        int idx = pick(tasks, n);
        if (idx == -1) {
            printf("  [t=%2d] IDLE (нет готовых задач)\n", t);
        } else {
            tasks[idx].remaining--;
            printf("  [t=%2d] выполняется %s  (осталось %d, дедлайн t=%d)\n",
                   t, tasks[idx].name, tasks[idx].remaining,
                   tasks[idx].abs_deadline);
        }
    }

    /* Итоги по пропускам */
    printf("\nИтоги (%s):\n", algo_name);
    int total_missed = 0;
    for (int i = 0; i < n; ++i) {
        printf("  %s: пропущено дедлайнов = %d\n", tasks[i].name, tasks[i].missed);
        total_missed += tasks[i].missed;
    }
    printf("  ВСЕГО пропусков: %d\n", total_missed);
}

int main(void) {
    /*
     * Набор из трёх периодических задач.
     *
     *  Task | period | exec | deadline
     *   T1  |   4    |  1   |   4
     *   T2  |   5    |  2   |   5
     *   T3  |   7    |  2   |   7
     *
     *  U = 1/4 + 2/5 + 2/7 ≈ 0.936  (93.6%)
     *  Граница RMS для 3 задач:  3*(2^(1/3) - 1) ≈ 0.779
     *  => RMS может НЕ справиться, а EDF — справится (U ≤ 1).
     */
    Task tasks[MAX_TASKS] = {
        { .name = "T1", .period = 4, .exec = 1, .deadline = 4 },
        { .name = "T2", .period = 5, .exec = 2, .deadline = 5 },
        { .name = "T3", .period = 7, .exec = 2, .deadline = 7 },
    };
    int n = 3;

    /* Запускаем обе симуляции на одинаковом наборе задач */
    simulate("Rate Monotonic (RMS)",          tasks, n, pick_rms);
    simulate("Earliest Deadline First (EDF)", tasks, n, pick_edf);

    printf("\nГотово.\n");
    return 0;
}
