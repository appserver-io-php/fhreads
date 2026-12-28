# Tests

| Directory | Content |
|---|---|
| `v2/` | tests of the appserver fork of pthreads v2 |
| `v3/` | tests of pthreads v3 that apply to this API |
| `features/` | behaviour of fhreads |
| `stress/` | concurrency, deterministic result |

`helpers.inc` contains `sync_set()`, `sync_wait()`, `sync_inc()`, `sync_until()` (built on `synchronized/wait/notify`) and `thrown()`.

## Changes that apply to all ported tests

`join()` where the output order depends on it, `%d` for object ids, declared members instead of reads of undefined ones,
wait/notify instead of `sleep()`.

## v2 tests adapted to the semantics of fhreads

- `class-defaults`, `pools`: used protected members from outside; `private`/`protected` have their normal meaning now.
- `complex-statics-set-null`: prints only the stream of the current thread; statics with resources are copied.
- `exception-handler`: checks selected parts of the exception instead of its complete dump.
- `global-voodoo`: the closure uses `global $var`; the block has its own local variables, not the global symbol table.
- `gone`: the object survives its creating thread instead of being "gone".
- `graceful-fatalities`, `stateful-fatalities`: since PHP 8 `@` does not hide an uncaught Error, its message is expected.
- `isset-unset`, `shift-pop`: integer keys are dumped as `[0]`, long loops are compared instead of printed.
- `killed-info`: kills the thread only after it has entered `run()`; an additional `message` is accepted.
- `objects-from-closures`, `pools-default`: check class and members, not the generated class name and internal members.
- `runtime-inheritance`: the subclass is declared after `Threaded::extend()`, PHP 8 binds it too early otherwise.
- `stack-by-reference`: an object without another reference is accepted and kept alive, there is no exception.
- `statics-thorn-in-other-side`, `complex-statics-set-null`: were XFAIL, now expected to pass.

## v2 tests not ported

- `legacy-ctor`: PHP 8 has no legacy constructors.

## v3 tests adapted

- `anon-*`: `Threaded` instead of `Collectable`, which is a class of its own here.
- `class-static-properties`, `lexical-vars`, `no-inheritance-anon-class`: plain objects and streams are copied, not nulled.
- `magic-methods-*`: interceptors run only for missing or inaccessible members, as in PHP; v3 always called them.
- `object-comparison`: `===` instead of `==`.
- `resource-keeping`: no identity of two reads of the same stream member.
- `workers-no-join`, `workers-no-start`: exception class only.
- `workers-ok-unstack`: `unstack()` clears the stack (v2), it does not return the task.

## v3 tests not ported

- `socket-*`: no `Socket` class. `volatile-arrays`, `volatile-objects`: arrays are not converted to `Volatile`.
- `immutable-threaded-members`: Threaded members can be replaced. `no-cloning`: see `features/clone.phpt`.
- `iterator-no-refs`: see `features/foreach-by-reference.phpt`. `legacy-ctor`: as above.
- `crazy-refcounting-stuff`: no `addRef()`/`delRef()`.
- `exception-handler` (v3 version), `exception-handler-fail`, `exception-handler-options`: v2 does not inherit the exception handler.
- `threaded-extend-abstract`: turns an internal class with its own object layout into a Threaded.
- `workers-no-stack`, `workers-no-unstack`, `workers-no-collect`: v2 has no such restriction, see `features/worker-stack-from-other-threads.phpt`.
- `workers-no-shutdown-before-start`: v2 returns false, v3 throws; left open.
- Tests that also exist in v2 were ported once, in `v2/`.

`Threaded::extend()`: v2 changed the parent of an existing class. fhreads refuses that, because classes are immutable and shared
between threads (OPcache). `v2/runtime-inheritance`, `v3/runtime-inheritance-volatile` and `features/extend-errors` test the refusal.
