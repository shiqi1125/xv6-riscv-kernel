// Small test harness shared by the stress test programs.
// Each test runs in its own child process so a crash or a kill
// only fails that test.

#define CHECK(cond, what) do { \
    if(!(cond)){ \
      printf("%s: FAILED: %s (line %d)\n", s, (what), __LINE__); \
      exit(1); \
    } \
  } while(0)

struct test {
  void (*f)(char *);
  char *name;
};

static int
run(struct test *t)
{
  int pid, xstatus;

  printf("test %s: ", t->name);
  if((pid = fork()) < 0){
    printf("runtest: fork error\n");
    exit(1);
  }
  if(pid == 0){
    t->f(t->name);
    exit(0);
  }
  wait(&xstatus);
  printf(xstatus == 0 ? "OK\n" : "FAILED\n");
  return xstatus == 0;
}

// Run every test, or only the one named on the command line.
static void
runall(char *suite, struct test *tests, int argc, char **argv)
{
  int failed = 0, ran = 0;
  char *only = argc > 1 ? argv[1] : 0;

  printf("%s starting\n", suite);
  // the name ends the table: a function can legitimately sit at
  // address 0 in an xv6 user program.
  for(struct test *t = tests; t->name; t++){
    if(only && strcmp(only, t->name) != 0)
      continue;
    ran++;
    if(!run(t))
      failed++;
  }
  if(ran == 0){
    printf("%s: no test named %s\n", suite, only);
    exit(1);
  }
  if(failed){
    printf("%s: %d of %d tests FAILED\n", suite, failed, ran);
    exit(1);
  }
  printf("%s: ALL %d TESTS PASSED\n", suite, ran);
  exit(0);
}

// Wait for n children and return how many exited with status 0.
static int
waitall(int n)
{
  int ok = 0, st;
  for(int i = 0; i < n; i++){
    if(wait(&st) < 0)
      break;
    if(st == 0)
      ok++;
  }
  return ok;
}
