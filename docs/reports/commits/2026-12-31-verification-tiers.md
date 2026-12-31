# Centurion verification tiers

## 1. Executive Summary

Centurion now offers local checks for edits and integration work.
The development command completed 69 tests in 48.121 s with an incremental build.
The earlier standard CTest run took 1,845.10 s for 74 tests.
The five additional tests cover live VictoriOS and the three-stage compiler bootstrap.
The default command, full command and merge command retain all fourteen gates.
Local runs cannot supply merge evidence.
The selector keeps every unit test when it cannot resolve a change.

## 2. Architectural and Behavioural Analysis

The script validates the command before it starts a build.
It measures each stage and reports the total duration on success or failure.
The merge path rejects filters and runs the standard and coverage suites independently.

```mermaid
flowchart TD
    Input[Check arguments] --> Local{Local tier?}
    Local -->|Yes| Build[Incremental Clang build]
    Build --> Select[Read CTest inventory and Ninja inputs for focused runs]
    Select --> Tests[Run local checks]
    Local -->|No| Full[Run all 14 gates]
    Full --> Result[Require every stage to pass]
```

The change filter combines tracked edits against HEAD with untracked files that Git reports.
It maps headers to objects and follows transitive link dependencies.
The module filter selects consumers of one compiler archive.
The runner always retains script tests within the selected tier.
Integration can run an external library bucket and writes its results under the build directory.

## 3. Quantitative Results

The host used the Fedora profile, a warm build and four CTest workers.
Each row reports one run. Local times include configuration, the incremental build and test selection.
The reference time measures the previous standard CTest stage alone.

| Run | Tests passed | Elapsed time in s |
| --- | ---: | ---: |
| Quick with mixed changes | 60 | 12.225 |
| Quick for Sema | 33 | 11.819 |
| Development | 69 | 48.121 |
| Development for the lexer | 45 | 48.273 |
| Integration without an external bucket | 73 | 1100.669 |
| Previous standard CTest | 74 | 1845.100 |

```mermaid
xychart-beta
    title "Local elapsed time"
    x-axis ["Quick", "Sema", "Dev", "Lexer"]
    y-axis "Time in s" 0 --> 50
    bar [12.225, 11.819, 48.121, 48.273]
```

The ratio compares the time to local feedback with the previous standard suite.

$$
R = \frac{1845.10}{48.121} \approx 38.34
$$

The development command defers five tests.

$$
N_{\mathrm{dev}} = 74 - 5 = 69
$$

The lexer filter reduced the test count. The oracle and conformance runner still determined the elapsed time.
The four live tests took 998.63 s. Integration exceeded its 900 s target.

## 4. Verification Evidence

The [schedule tests](../../../tests/verification/test_gate_schedule.py) compare the default, full and merge commands.
They inject a failure at each recorded build or verification command and require immediate termination.
They check the Git input set, shared headers, stale records and a transitive Ninja graph.
The tests also reject merge filters and invalid worker counts.

## 5. Risks and Limitations

Ninja cannot describe every input that a program reads at runtime.
Use the complete development tier for changes to runtime data.
A module filter ignores unrelated changes in the working tree.
The merge command remains mandatory. Repository administrators control branch protection outside this runner.
