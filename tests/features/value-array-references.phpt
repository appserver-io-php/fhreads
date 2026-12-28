--TEST--
References inside arrays are stored by value
--FILE--
<?php
class T extends Thread {
    public $array;

    public function run() {
        $local = $this->array;
        $local['a'] = 'child';
        $this->array = $local;
    }
}

$x = 1;
$y = ['inner' => 1];
$array = ['a' => &$x, 'b' => &$x, 'c' => &$y];

$t = new T;
$t->array = $array;
$x = 2;
$y['inner'] = 2;

var_dump($t->array === ['a' => 1, 'b' => 1, 'c' => ['inner' => 1]]);
$t->start();
$t->join();
var_dump($t->array['a'], $t->array['b'], $x);
?>
--EXPECT--
bool(true)
string(5) "child"
int(1)
int(2)
