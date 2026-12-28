--TEST--
Threaded::extend() refuses interfaces, traits and classes with a parent
--FILE--
<?php
interface I {}
trait T {}
class P {}
class C extends P {}

foreach (['I', 'T', 'C', 'Missing'] as $class) {
    try {
        Threaded::extend($class);
        echo "$class: accepted\n";
    } catch (Throwable $e) {
        echo "$class: refused\n";
    }
}
?>
--EXPECT--
I: refused
T: refused
C: refused
Missing: refused
