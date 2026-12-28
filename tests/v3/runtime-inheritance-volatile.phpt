--TEST--
Volatile::extend()
--FILE--
<?php
class Other {}
class Already extends Volatile {}

var_dump(Volatile::extend("Already"));
try {
    Volatile::extend("Other");
} catch (RuntimeException $e) {
    echo $e->getMessage(), "\n";
}
?>
--EXPECT--
bool(true)
fhreads cannot change the parent of Other at runtime, declare it with "extends Volatile"
