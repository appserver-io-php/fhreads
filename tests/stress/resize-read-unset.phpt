--TEST--
Stress: one object grows and shrinks while others read, count and iterate it
--FILE--
<?php
class Writer extends Thread {
    public $data;
    public $id;
    public function __construct($data, $id) {
        $this->data = $data;
        $this->id = $id;
    }
    public function run() {
        $data = $this->data;
        for ($round = 0; $round < 30; $round++) {
            for ($i = 0; $i < 500; $i++) {
                $data["{$this->id}-$i"] = "{$this->id}-$i:" . str_repeat('x', $i % 50);
            }
            for ($i = 0; $i < 500; $i++) {
                unset($data["{$this->id}-$i"]);
            }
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
            for ($i = 0; $i < 500; $i += 7) {
                $value = $data["2-$i"] ?? null;
                if ($value !== null && $value !== "2-$i:" . str_repeat('x', $i % 50)) $bad++;
            }
            foreach ($data as $key => $value) {
                if ($key !== 'fixed' && !str_starts_with($value, "$key:")) $bad++;
            }
            if ($data['fixed'] !== [1, 2, 3] || !isset($data->fixed) || count($data) < 1) $bad++;
        } while (!$stop);
        $this->bad = $bad;
    }
}
$data = new Threaded;
$data['fixed'] = [1, 2, 3];
$control = new Threaded;
$control->stop = false;
$readers = $writers = [];
for ($i = 0; $i < 6; $i++) {
    $readers[$i] = new Reader($data, $control);
    $readers[$i]->start();
    $writers[$i] = new Writer($data, $i);
    $writers[$i]->start();
}
foreach ($writers as $writer) $writer->join();
$control->stop = true;
$bad = 0;
foreach ($readers as $reader) {
    $reader->join();
    $bad += $reader->bad;
}
var_dump($bad, count($data));
?>
--EXPECT--
int(0)
int(1)
