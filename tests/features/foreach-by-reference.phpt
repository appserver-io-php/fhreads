--TEST--
Iterating by reference is refused
--FILE--
<?php
$t = new Threaded;
$t[] = 1;
try {
    foreach ($t as &$value) {
        $value = 2;
    }
} catch (Throwable $e) {
    echo "refused\n";
}
var_dump($t[0]);
?>
--EXPECT--
refused
int(1)
