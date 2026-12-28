--TEST--
Threads that were not joined finish before the process ends
--FILE--
<?php
require __DIR__ . '/../helpers.inc';

class T extends Thread {
    public $gate;
    public function __construct($gate) { $this->gate = $gate; }
    public function run() {
        sync_wait($this->gate, 'open');
        usleep(20000);
        echo "finished\n";
    }
}
$gate = new Threaded;
$threads = [];
for ($i = 0; $i < 3; $i++) {
    $threads[$i] = new T($gate);
    $threads[$i]->start();
}
echo "end of script\n";
sync_set($gate, 'open');
?>
--EXPECT--
end of script
finished
finished
finished
