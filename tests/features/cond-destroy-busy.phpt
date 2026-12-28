--TEST--
A condition cannot be destroyed while threads wait for it, handles are not mixed up
--FILE--
<?php
class T extends Thread {
    public $c, $m, $ready = false, $result;
    public function __construct($c, $m) { $this->c = $c; $this->m = $m; }
    public function run() {
        Mutex::lock($this->m);
        $this->ready = true;
        $this->result = Cond::wait($this->c, $this->m);
        Mutex::unlock($this->m);
    }
}
$c = Cond::create();
$m = Mutex::create();
$t = new T($c, $m);
$t->start();
while (!$t->ready) usleep(100);
Mutex::lock($m); /* now it waits */
try {
    Cond::destroy($c);
} catch (RuntimeException $e) {
    echo $e->getMessage(), "\n";
}
Cond::signal($c);
Mutex::unlock($m);
$t->join();
var_dump($t->result, Cond::destroy($c));
$other = Mutex::create();
foreach ([fn() => Mutex::lock($c), fn() => Cond::signal($c), fn() => Cond::wait($c, $m), fn() => Cond::signal($other)] as $f) {
    try { $f(); } catch (RuntimeException $e) { echo $e->getMessage(), "\n"; }
}
var_dump(Mutex::destroy($m), Mutex::destroy($other));
?>
--EXPECT--
fhreads has detected that threads are waiting for the condition
bool(true)
bool(true)
fhreads has detected that the variable passed is not a valid mutex
fhreads has detected that the variable passed is not a valid condition
fhreads has detected that the variable passed is not a valid condition
fhreads has detected that the variable passed is not a valid condition
bool(true)
bool(true)
