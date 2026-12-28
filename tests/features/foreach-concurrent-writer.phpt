--TEST--
foreach while another thread appends and removes
--FILE--
<?php
require __DIR__ . '/../helpers.inc';

class Writer extends Thread {
    public $data;
    public $stop = false;

    public function __construct($data) {
        $this->data = $data;
    }
    public function run() {
        for ($i = 0; !$this->stop; $i++) {
            $this->data["k$i"] = $i;
            unset($this->data['k' . ($i - 20)]);
        }
    }
}

$data = new Threaded;
$data['first'] = 'fixed';
$writer = new Writer($data);
$writer->start();
$bad = 0;
for ($round = 0; $round < 2000; $round++) {
    $seen = [];
    foreach ($data as $key => $value) {
        if (isset($seen[$key]) || ($key === 'first' ? $value !== 'fixed' : $key !== "k$value")) {
            $bad++;
        }
        $seen[$key] = true;
    }
    if (!isset($seen['first'])) {
        $bad++;
    }
}
$writer->stop = true;
$writer->join();
var_dump($bad);
?>
--EXPECT--
int(0)
