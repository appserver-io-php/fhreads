--TEST--
Stress: after a notification every reader sees the new value, never a cached one
--FILE--
<?php
class Reader extends Thread {
    public $data;
    public $barrier;
    public $bad;
    public function __construct($data, $barrier) {
        $this->data = $data;
        $this->barrier = $barrier;
    }
    public function run() {
        $data = $this->data;
        $barrier = $this->barrier;
        $bad = 0;
        for ($round = 1; $round <= 300; $round++) {
            $barrier->synchronized(function () use ($barrier, $round) {
                while ($barrier->round < $round) $barrier->wait();
            });
            /* repeated reads fill the cache of the handle */
            for ($i = 0; $i < 20; $i++) {
                if ($data->n !== $round || $data->text !== "round $round" || $data['list'] !== [$round]) $bad++;
            }
            $barrier->synchronized(function () use ($barrier) {
                $barrier->ready++;
                $barrier->notify();
            });
        }
        $this->bad = $bad;
    }
}
$data = new Threaded;
$barrier = new Threaded;
$barrier->round = 0;
$barrier->ready = 0;
$readers = [];
for ($i = 0; $i < 8; $i++) {
    $readers[$i] = new Reader($data, $barrier);
    $readers[$i]->start();
}
for ($round = 1; $round <= 300; $round++) {
    $data->n = $round;
    $data->text = "round $round";
    $data->list = [$round];
    $barrier->synchronized(function () use ($barrier, $round) {
        $barrier->ready = 0;
        $barrier->round = $round;
        $barrier->notify();
        while ($barrier->ready < 8) $barrier->wait();
    });
}
$bad = 0;
foreach ($readers as $reader) {
    $reader->join();
    $bad += $reader->bad;
}
var_dump($bad);
?>
--EXPECT--
int(0)
