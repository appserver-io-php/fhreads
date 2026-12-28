--TEST--
foreach: order, keys, protected members, nesting and break
--FILE--
<?php
class T extends Threaded {
    public $a = 1;
    protected $b = 2;
    private $c = 3;
}
$t = new T;
$t['d'] = 4;
$t[10] = 5;
foreach ($t as $key => $value) {
    echo "$key=$value ";
}
echo "\n";

/* nested loops over the same object are independent */
$pairs = 0;
foreach ($t as $x) {
    foreach ($t as $y) {
        $pairs++;
    }
}
var_dump($pairs);

foreach ($t as $key => $value) {
    if ($key === 'b') {
        break;
    }
}
var_dump($key);

var_dump(iterator_to_array($t) === ['a' => 1, 'b' => 2, 'c' => 3, 'd' => 4, 10 => 5]);
var_dump($t->getIterator() instanceof Iterator);
var_dump([...array_values(iterator_to_array($t))] === [1, 2, 3, 4, 5]);
?>
--EXPECT--
a=1 b=2 c=3 d=4 10=5 
int(25)
string(1) "b"
bool(true)
bool(true)
bool(true)
