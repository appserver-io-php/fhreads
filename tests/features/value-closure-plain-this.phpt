--TEST--
A closure that uses $this takes a plain object along, others do without
--FILE--
<?php
class Plain {
    public $v = 7;
    public $self;
    public function using() { return function () { return $this->v; }; }
    public function asking() { return function () { return isset($this) ? 'bound' : 'unbound'; }; }
    public function without() { return function () { return 'ok'; }; }
    public function method() { return $this->v; }
}
$t = new Threaded;
$plain = new Plain;
$t->c = $plain->using();
$copy = $t->c;
$plain->v = 8;
var_dump($copy());
$t->c = $plain->asking();
var_dump(($t->c)());
$t->c = $plain->method(...);
var_dump(($t->c)());
$t->c = (new ArrayObject([1, 2]))->count(...);
var_dump(($t->c)());

/* $this cannot be copied, but nobody misses it */
$plain->self = (function () { yield 1; })();
$t->c = $plain->without();
var_dump(($t->c)());
try {
    $t->c = $plain->using();
} catch (RuntimeException $e) {
    echo $e->getMessage(), "\n";
}

/* $this contains the closure */
$plain->self = $plain->using();
$t->c = $plain->self;
$c = $t->c;
var_dump($c(), (new ReflectionFunction($c))->getClosureThis()->self === $c);
?>
--EXPECT--
int(7)
string(5) "bound"
int(8)
int(2)
string(2) "ok"
fhreads cannot store an instance of Generator in a Threaded object
int(8)
bool(true)
