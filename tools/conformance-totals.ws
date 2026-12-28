// CE-03. Crashes are also part of the failed evaluations.
record Suite { evaluated: int, passed: int, crashes: int, regressions: int }
record Totals { passed: int, failed: int, crashes: int, regressions: int }
fn totals(suites: [Suite]) -> Totals {
  var passed = 0;
  var failed = 0;
  var crashes = 0;
  var regressions = 0;
  for suite in suites {
    passed = passed + suite.passed;
    failed = failed + (suite.evaluated - suite.passed);
    crashes = crashes + suite.crashes;
    regressions = regressions + suite.regressions;
  }
  return Totals { passed: passed, failed: failed, crashes: crashes, regressions: regressions };
}
