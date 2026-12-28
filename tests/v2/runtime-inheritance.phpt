--TEST--
Threaded::extend()
--FILE--
<?php
class Other {}
class Already extends Threaded {}

/* Classes are immutable today: extend() reports what is, it changes nothing. */
var_dump(Threaded::extend("Already"));
try {
    Threaded::extend("Other");
} catch (RuntimeException $e) {
    echo $e->getMessage(), "\n";
}
var_dump(is_subclass_of("Other", "Threaded"));
?>
--EXPECT--
bool(true)
fhreads cannot change the parent of Other at runtime, declare it with "extends Threaded"
bool(false)
