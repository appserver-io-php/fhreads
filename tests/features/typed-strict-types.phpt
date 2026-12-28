--TEST--
strict_types applies to typed members
--FILE--
<?php
declare(strict_types=1);

class T extends Threaded {
    public int $int = 0;
    public float $float = 0.0;
}

$t = new T;
try {
    $t->int = "42";
} catch (TypeError $e) {
    echo $e->getMessage(), "\n";
}
$t->float = 3;
var_dump($t->int, $t->float);
?>
--EXPECT--
Cannot assign string to property T::$int of type int
int(0)
float(3)
