// Prints the QR code of each argument for tests/qr_code_test.py: its side, then one row a line, # for a black module.
#include <stdio.h>

#include "qr_code.h"

int main(int argc, char **argv) {
    static QrCode q;
    for (int i = 1; i < argc; i++) {
        printf("%d\n", qr_encode(&q, argv[i]));
        for (int y = 0; y < q.side; y++, putchar('\n'))
            for (int x = 0; x < q.side; x++) putchar(q.dark[y][x] ? '#' : '.');
    }
    return 0;
}
