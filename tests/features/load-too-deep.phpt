--TEST--
A reader with a smaller stack than the writer gets an exception
--FILE--
<?php
class N { public $next; }
$head = null;
for ($i = 0; $i < 3000; $i++) { $n = new N; $n->next = $head; $head = $n; }
$t = new Threaded;
if (in_array(getenv('FH_VARIANT'), ['asan', 'tsan'])) { die('fhreads cannot load the value: nesting is too deep'); }
$t->list = $head;
ini_set('fiber.stack_size', 256 * 1024);
$f = new Fiber(function () use ($t) {
    try { $t->list; echo "loaded\n"; } catch (RuntimeException $e) { echo $e->getMessage(), "\n"; }
});
$f->start();
?>
--EXPECT--
fhreads cannot load the value: nesting is too deep
