--TEST--
Stress: shift() and pop() hand out every member exactly once
--FILE--
<?php
class T extends Thread {
    public $data;
    public $sum;
    public $n;
    public $method;
    public function __construct($data, $method) {
        $this->data = $data;
        $this->method = $method;
    }
    public function run() {
        $sum = $n = 0;
        $method = $this->method;
        while (($value = $this->data->$method()) !== null) {
            $sum += is_string($value) ? (int) $value : $value;
            $n++;
        }
        $this->sum = $sum;
        $this->n = $n;
    }
}
$data = new Threaded;
$values = [];
for ($i = 1; $i <= 100000; $i++) {
    $values[] = $i % 2 ? $i : "$i-string";
}
$data->merge($values);
$threads = [];
for ($i = 0; $i < 16; $i++) {
    $threads[$i] = new T($data, $i % 2 ? 'shift' : 'pop');
    $threads[$i]->start();
}
$sum = $n = 0;
foreach ($threads as $thread) {
    $thread->join();
    $sum += $thread->sum;
    $n += $thread->n;
}
var_dump($n, $sum === intdiv(100000 * 100001, 2), count($data));
?>
--EXPECT--
int(100000)
bool(true)
int(0)
