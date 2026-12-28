--TEST--
PHP bug: several threads putenv() the same variable
--DESCRIPTION--
Not part of the suite, as it fails without any help of ours. putenv() remembers
the previous value as a pointer to the string in environ. That string belongs to
the thread that set it and is freed when that thread's request ends; the other
thread then puts the dangling pointer back into environ. ASan reports a
heap-use-after-free in whoever reads the environment next.
--EXTENSIONS--
tsprobe
--FILE--
<?php
var_dump(tsprobe_run('putenv("TSPROBE_X=1"); getenv(); $_SERVER["argv"] ?? 0;', 8, 50));
?>
--EXPECT--
int(8)
