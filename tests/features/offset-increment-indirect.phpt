--TEST--
++ on an offset has no effect, as with every ArrayAccess object
--FILE--
<?php
$t = new Threaded;
$t['n'] = 1;
$t['n']++;
var_dump($t['n']);
?>
--EXPECTF--
Notice: Indirect modification of overloaded element of Threaded has no effect in %s on line %d
int(1)
