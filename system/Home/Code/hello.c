// hello.c - plain C on Ziggurat. Run it with:  run /Home/Code/hello.c
// (or open it in the editor and press F5)
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define SQUARE(x) ((x) * (x))
#define COUNT 10

typedef struct Node {
    int value;
    struct Node *next;
} Node;

static int calls = 0;

int fib(int n) {
    calls++;
    return n < 2 ? n : fib(n - 1) + fib(n - 2);
}

Node *push(Node *head, int v) {
    Node *n = malloc(sizeof(Node));
    n->value = v;
    n->next = head;
    return n;
}

int main(int argc, char *argv[]) {
    printf("Hello from C on Ziggurat!\n");
    printf("program: %s, %d argument(s)\n", argv[0], argc - 1);

    for (int i = 1; i <= 5; i++)
        printf("%d squared is %d\n", i, SQUARE(i));

    printf("fib(20) = %d after %d calls\n", fib(20), calls);

    Node *list = NULL;
    for (int i = 0; i < COUNT; i++) list = push(list, i * 3);
    int sum = 0;
    for (Node *n = list; n; n = n->next) sum += n->value;
    printf("sum of the list: %d\n", sum);

    char name[64];
    strcpy(name, "Ziggurat");
    strcat(name, " OS");
    printf("%s has %d letters, upper: ", name, (int)strlen(name));
    for (int i = 0; name[i]; i++) putchar(toupper(name[i]));
    printf("\n");

    double r = 2.5;
    printf("circle area with r=%.1f: %.3f\n", r, 3.14159265 * r * r);

    FILE *f = fopen("/Home/Code/out.txt", "w");
    fprintf(f, "written by hello.c, sum %d\n", sum);
    fclose(f);
    printf("wrote /Home/Code/out.txt\n");

    unsigned char b = 250;
    b += 10;
    printf("unsigned char wraps: %d\n", b);
    return 0;
}
