--TEST--
A stream of the creator used by a worker and its task
--FILE--
<?php
class myWorker extends Worker {
    public $foreignResource;

    public function __construct($useResource) {
        $this->foreignResource = $useResource;
        var_dump(is_resource($useResource), is_resource($this->foreignResource));
    }

    public function run() {
        /* occupy resource ids of this thread */
        $local = tmpfile();
        echo "worker\n";
        var_dump(is_resource($this->foreignResource));
        $foreignResource = $this->foreignResource;
        var_dump(is_resource($foreignResource));
        fclose($local);
    }
}

class Work extends Threaded {
    public function run() {
        echo "task\n";
        $foreignResource = $this->worker->foreignResource;
        var_dump(is_resource($foreignResource));
        var_dump(fwrite($foreignResource, '42'));
    }
}

$fp = tmpfile();

$task = new Work();
$worker = new myWorker($fp);
$worker->start();
$worker->stack($task);
var_dump($worker->shutdown());

echo "creator\n";
var_dump(is_resource($fp) && rewind($fp));
var_dump(fread($fp, 2));
var_dump(fclose($fp));
var_dump(is_resource($fp));
?>
--EXPECT--
bool(true)
bool(true)
worker
bool(true)
bool(true)
task
bool(true)
int(2)
bool(true)
creator
bool(true)
string(2) "42"
bool(true)
bool(false)
