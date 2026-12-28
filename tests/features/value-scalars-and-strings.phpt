--TEST--
Scalars and strings survive the way through another thread
--FILE--
<?php
class T extends Thread {
    public $in;
    public $out;

    public function __construct($in, $out) {
        $this->in = $in;
        $this->out = $out;
    }

    public function run() {
        foreach ($this->in as $key => $value) {
            $this->out[$key] = $value;
        }
    }
}

$values = [
    'null' => null, 'true' => true, 'false' => false,
    'zero' => 0, 'one' => 1, 'min' => PHP_INT_MIN, 'max' => PHP_INT_MAX,
    'float' => 1.5, 'negative' => -0.1, 'inf' => INF, '-inf' => -INF, 'eps' => PHP_FLOAT_EPSILON,
    'empty' => '', 'char' => 'a', 'numeric' => '123', 'binary' => "a\0b\xff\0",
    'utf8' => "äöü€😀", 'long' => str_repeat('0123456789', 100000), 'dynamic' => 'x' . getmypid(),
];
$in = new Threaded;
foreach ($values as $key => $value) {
    $in[$key] = $value;
}
$t = new T($in, new Threaded);
$t->start();
$t->join();

var_dump(count($t->out) === count($values));
foreach ($values as $key => $value) {
    if ($t->out[$key] !== $value || $in[$key] !== $value) {
        echo "$key differs\n";
    }
}
$in['nan'] = NAN;
$in['minus zero'] = -0.0;
var_dump(is_nan($in['nan']), 1 <=> fdiv(1, $in['minus zero']));
?>
--EXPECT--
bool(true)
bool(true)
int(1)
