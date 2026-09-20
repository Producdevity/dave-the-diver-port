extern int fixture_run(void);
extern void host_finalize(int value);

int dependent_state;

__attribute__((constructor)) static void initialize(void) {
    dependent_state = fixture_run() + 1;
}

__attribute__((destructor)) static void finalize(void) {
    host_finalize(3);
}
