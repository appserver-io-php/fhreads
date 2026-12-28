--TEST--
PHP code runs in several threads at once
--EXTENSIONS--
tsprobe
--FILE--
<?php
var_dump(tsprobe_run('$a = []; for ($i = 0; $i < 1000; $i++) $a["k$i"] = [$i];', 8, 3));
?>
--EXPECT--
int(8)
