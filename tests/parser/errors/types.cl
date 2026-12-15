module p;

class Bad {
    void run() {
        Int[][] g = new Int[][3];
        Int a = 1, b;
        switch (a) {
            case 1 -> a = 2;
            case 2:
                a = 3;
        }
        Int[] h = new Int[];
    }
}

enum E {
    A, B
    void f() {}
}
