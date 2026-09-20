extern int host_add(int a, int b);
extern void host_finalize(int value);

int fixture_state;
int fixture_value = 7;
int *fixture_pointer = &fixture_value;

__attribute__((constructor)) static void initialize(void) {
    fixture_state = host_add(fixture_value, -2);
}

int fixture_run(void) {
    return host_add(fixture_state, *fixture_pointer);
}

__attribute__((destructor(101))) static void finalize_first(void) {
    host_finalize(1);
}

__attribute__((destructor(202))) static void finalize_second(void) {
    host_finalize(2);
}
