// hello.cpp - C++ on Ziggurat: classes, methods, constructors, references,
// strings, new/delete, cout and cin. Run it with:  run /Home/Code/hello.cpp
#include <iostream>
#include <string>
using namespace std;

class Point {
public:
    int x, y;
    Point(int px, int py) : x(px), y(py) {}
    int manhattan() { return abs(x) + abs(y); }
    void move(int dx, int dy) {
        x += dx;
        y += dy;
    }
    void print() { cout << "(" << x << ", " << y << ")"; }
};

class Counter {
    int count;
public:
    Counter() { count = 0; }
    void add(int n) { count += n; }
    int get() { return count; }
};

void swap_ints(int &a, int &b) {
    int t = a;
    a = b;
    b = t;
}

string greet(string name) {
    return "Hello, " + name + "!";
}

int main() {
    cout << "C++ on Ziggurat" << endl;

    Point p(3, -4);
    cout << "p = ";
    p.print();
    cout << ", distance " << p.manhattan() << endl;
    p.move(1, 1);
    cout << "moved: ";
    p.print();
    cout << endl;

    Point *q = new Point(10, 20);
    q->move(-5, -5);
    cout << "on the heap: " << q->x << " " << q->y << endl;
    delete q;

    Counter c;
    for (int i = 1; i <= 10; i++) c.add(i);
    cout << "1 + 2 + ... + 10 = " << c.get() << endl;

    int a = 1, b = 2;
    swap_ints(a, b);
    cout << "swapped: a=" << a << " b=" << b << endl;

    string s = greet("Ziggurat");
    cout << s << " (" << s.length() << " characters)" << endl;
    if (s == "Hello, Ziggurat!") cout << "string compare works" << endl;

    auto pi = 3.14159;
    cout << "auto double: " << pi * 2 << endl;

    cout << "What is your name? ";
    string name;
    cin >> name;
    cout << greet(name) << endl;
    return 0;
}
