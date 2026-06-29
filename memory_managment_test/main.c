#include <stdio.h>
#include <stdlib.h>
#include <time.h>

long sum_array(int **arr, int rows, int cols) {
    long sum = 0;
    for (int i = 0; i < rows; i++) {
        for (int j = 0; j < cols; j++) {
            sum += arr[i][j];
        }
    }
    return sum;
}

void fill_array(int **arr, int rows, int cols) {
    srand((unsigned)time(NULL));
    for (int i = 0; i < rows; i++) {
        for (int j = 0; j < cols; j++) {
            arr[i][j] = rand() % 100;
        }
    }
}

void print_array(int **arr, int rows, int cols) {
    printf("\nGenerated array (%dx%d):\n", rows, cols);
    for (int i = 0; i < rows; i++) {
        for (int j = 0; j < cols; j++) {
            printf("%4d ", arr[i][j]);
        }
        printf("\n");
    }
}

int read_positive_int(const char *name, int *value) {
    printf("Enter number of %s: ", name);
    if (scanf("%d", value) != 1 || *value <= 0) {
        fprintf(stderr, "Invalid input for %s.\n", name);
        return 0;
    }
    return 1;
}

int read_dimensions(int *R, int *C) {
    return read_positive_int("rows (R)", R)
        && read_positive_int("columns (C)", C);
}

int main(void) {
    int R, C;

    if (!read_dimensions(&R, &C)) {
        return 1;
    }

    int **arr = (int **)malloc(R * sizeof(int *));
    if (arr == NULL) {
        fprintf(stderr, "Memory allocation failed.\n");
        return 1;
    }
    for (int i = 0; i < R; i++) {
        arr[i] = (int *)malloc(C * sizeof(int));
        if (arr[i] == NULL) {
            fprintf(stderr, "Memory allocation failed.\n");
            for (int k = 0; k < i; k++) free(arr[k]);
            free(arr);
            return 1;
        }
    }

    fill_array(arr, R, C);
    print_array(arr, R, C);

    long total = sum_array(arr, R, C);
    printf("\nSum of all elements: %ld\n", total);

    for (int i = 0; i < R; i++) {
        free(arr[i]);
    }
    free(arr);

    return 0;
}
