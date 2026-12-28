--TEST--
Arrays: nesting, order, keys, holes and the next free index
--FILE--
<?php
class T extends Thread {
    public $in;
    public $out;

    public function __construct($in) {
        $this->in = $in;
    }

    public function run() {
        $this->out = $this->in;
    }
}

$deep = 'bottom';
for ($i = 0; $i < 100; $i++) {
    $deep = [$i => $deep];
}
$holes = range(0, 9);
unset($holes[3], $holes[9]);
$values = [
    'empty' => [],
    'list' => [1, 2.5, 'three', null, true],
    'order' => ['z' => 1, 'a' => 2, 5 => 3, -7 => 4, '08' => 5, '' => 6],
    'nested' => ['a' => ['b' => ['c' => [[], [[]]]]], 'd' => [1, [2, [3]]]],
    'holes' => $holes,
    'deep' => $deep,
    'large' => range(1, 50000),
    'strings' => array_map('strval', range(1, 1000)),
];
foreach ($values as $name => $value) {
    $t = new T($value);
    $t->start();
    $t->join();
    echo $name, ': ';
    var_dump($t->out === $value);
}

$holder = new Threaded;
$holder->holes = $holes;
$copy = $holder->holes;
$copy[] = 'next';
var_dump(array_key_last($copy));

/* the copy and the stored array are independent */
var_dump(count($holder->holes), count($copy));
?>
--EXPECT--
empty: bool(true)
list: bool(true)
order: bool(true)
nested: bool(true)
holes: bool(true)
deep: bool(true)
large: bool(true)
strings: bool(true)
int(10)
int(8)
int(9)
