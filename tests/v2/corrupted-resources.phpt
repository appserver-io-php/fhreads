--TEST--
Resources and objects are not corrupted by storing them (bug #39)
--FILE--
<?php
class Work extends Threaded {
    public function run() {}
}

class Test extends Thread {
    public $test;
    public $stream;

    public function run() {
        $test = new Work();
        $this->test = $test;
        print_r($this->test);
        var_dump($this->test);
        $stream = tmpfile();
        var_dump($stream);
        $this->stream = $stream;
        var_dump(stream_set_blocking($this->stream, false));
        var_dump($this->stream);
    }
}

$test = new Test();
$test->start();
$test->join();
?>
--EXPECTF--
Work Object
(
)
object(Work)#%d (0) {
}
resource(%d) of type (stream)
bool(true)
resource(%d) of type (stream)
