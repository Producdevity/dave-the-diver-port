extern int host_add(int a, int b);

int fixture_state;
int fixture_value = 7;
int *fixture_pointer = &fixture_value;

__attribute__((constructor)) static void initialize(void) {
    fixture_state = host_add(fixture_value, -2);
}

int fixture_run(void) {
    return host_add(fixture_state, *fixture_pointer);
}
