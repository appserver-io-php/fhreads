--TEST--
Stress: strings, arrays and objects are overwritten while others read them
--FILE--
<?php
class Value {
    public $a;
    public $b;
    public function __construct($n) {
        $this->a = $n;
        $this->b = [$n, "$n"];
    }
}
class Writer extends Thread {
    public $data;
    public $id;
    public function __construct($data, $id) {
        $this->data = $data;
        $this->id = $id;
    }
    public function run() {
        $data = $this->data;
        for ($i = 0; $i < 10000; $i++) {
            $n = $i * 10 + $this->id;
            $data->string = str_repeat(chr(65 + $n % 26), 1 + $n % 500);
            $data->array = ['n' => $n, 'list' => array_fill(0, $n % 20, $n), 'text' => "text $n"];
            $data->object = new Value($n);
            $data->mixed = $n % 2 ? $n : "$n";
        }
    }
}
class Reader extends Thread {
    public $data;
    public $control;
    public $bad;
    public function __construct($data, $control) {
        $this->data = $data;
        $this->control = $control;
    }
    public function run() {
        $data = $this->data;
        $bad = 0;
        do {
            $stop = $this->control->stop;
            $s = $data->string;
            if ($s !== str_repeat($s[0], strlen($s))) $bad++;
            $a = $data->array;
            if ($a['text'] !== "text {$a['n']}" || $a['list'] !== array_fill(0, $a['n'] % 20, $a['n'])) $bad++;
            $o = $data->object;
            if ($o->b !== [$o->a, "{$o->a}"]) $bad++;
            $m = $data->mixed;
            if ($m % 2 ? !is_int($m) : !is_string($m)) $bad++;
        } while (!$stop);
        $this->bad = $bad;
    }
}
$data = new Threaded;
$data->string = 'A';
$data->array = ['n' => 0, 'list' => [], 'text' => 'text 0'];
$data->object = new Value(0);
$data->mixed = '0';
$control = new Threaded;
$control->stop = false;
$readers = $writers = [];
for ($i = 0; $i < 4; $i++) {
    $writers[$i] = new Writer($data, $i);
    $writers[$i]->start();
}
for ($i = 0; $i < 8; $i++) {
    $readers[$i] = new Reader($data, $control);
    $readers[$i]->start();
}
foreach ($writers as $writer) $writer->join();
$control->stop = true;
$bad = 0;
foreach ($readers as $reader) {
    $reader->join();
    $bad += $reader->bad;
}
var_dump($bad);
?>
--EXPECT--
int(0)
