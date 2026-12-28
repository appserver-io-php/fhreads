--TEST--
Closures: bound variables, defaults, static variables, Threaded $this
--FILE--
<?php
class Counter extends Threaded {
    public $n = 0;

    public function incrementer() {
        return function ($by = 1) {
            return $this->n += $by;
        };
    }
    public function scoped() {
        return static fn() => self::hidden();
    }
    private static function hidden() {
        return 'private static';
    }
}

$t = new class extends Thread {
    public $closures;
    public $result;

    public function run() {
        foreach ($this->closures as $name => $closure) {
            echo $name, ': ', json_encode($closure(2)), "\n";
        }
        $inc = $this->closures['increment'];
        $inc();
        $y = 5;
        $this->result = fn($x) => $x * $y;
    }
};

$factor = 10;
$byRef = 1;
$counter = new Counter;
$t->closures = new Threaded;
$t->closures['use'] = function ($x) use ($factor) { return $x * $factor; };
$t->closures['arrow'] = fn($x) => [$x, $factor];
$t->closures['by reference'] = function ($x) use (&$byRef) { $byRef += $x; return $byRef; };
$t->closures['static variable'] = function ($x) { static $calls = 40; return $calls += $x; };
$t->closures['increment'] = $counter->incrementer();
$t->closures['scope'] = $counter->scoped();
$t->closures['nested'] = fn($x) => (function () use ($x) { return "inner $x"; })();
$t->closures['named'] = strrev(...);
$t->start();
$t->join();

var_dump($counter->n, $byRef);
var_dump(($t->result)(3));
var_dump((new ReflectionFunction($t->closures['increment']))->getClosureThis() === $counter);
?>
--EXPECT--
use: 20
arrow: [2,10]
by reference: 3
static variable: 42
increment: 2
scope: "private static"
nested: "inner 2"
named: "2"
int(3)
int(1)
int(15)
bool(true)
