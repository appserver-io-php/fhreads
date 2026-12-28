--TEST--
getIterator() beyond the end and moved while a value is loaded
--FILE--
<?php
$t = new Threaded;
$i = $t->getIterator();
var_dump($i->valid(), $i->current(), $i->key());
$t[] = 1;
$i = $t->getIterator();
for ($n = 0; $n < 2000; $n++) { $i->next(); $i->current(); $i->key(); }
var_dump($i->valid());

class P { public $p; public function __wakeup() { if ($i = $GLOBALS['it']) { $GLOBALS['it'] = null; $i->rewind(); } } }
$it = null;
$t = new Threaded;
$t[] = [new P, str_repeat('q', 50), new P];
$i = $t->getIterator();
$i->valid();
$it = $i;
$t[0] = 1;
var_dump(count($i->current()));
?>
--EXPECT--
bool(false)
NULL
NULL
bool(false)
int(3)
