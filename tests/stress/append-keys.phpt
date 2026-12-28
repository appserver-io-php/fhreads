--TEST--
Stress: concurrent appends never lose or overwrite a member
--FILE--
<?php
class T extends Thread {
    public $data;
    public $id;
    public function __construct($data, $id) {
        $this->data = $data;
        $this->id = $id;
    }
    public function run() {
        for ($i = 0; $i < 5000; $i++) {
            $this->data[] = $this->id * 5000 + $i;
        }
    }
}
$data = new Threaded;
$threads = [];
for ($i = 0; $i < 16; $i++) {
    $threads[$i] = new T($data, $i);
    $threads[$i]->start();
}
foreach ($threads as $thread) $thread->join();
$values = iterator_to_array($data);
var_dump(count($values), array_keys($values) === range(0, 79999));
/* the appends of every single thread are in order */
$last = array_fill(0, 16, -1);
$unordered = 0;
foreach ($values as $value) {
    $id = intdiv($value, 5000);
    $unordered += $value <= $last[$id];
    $last[$id] = $value;
}
sort($values);
var_dump($unordered, $values === range(0, 79999));
?>
--EXPECT--
int(80000)
bool(true)
int(0)
bool(true)
