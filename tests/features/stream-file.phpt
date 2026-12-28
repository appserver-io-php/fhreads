--TEST--
A file stream of the creator is written by several threads
--FILE--
<?php
class T extends Thread {
    public $stream;
    public $n;
    public function __construct($stream, $n) {
        $this->stream = $stream;
        $this->n = $n;
    }
    public function run() {
        fwrite($this->stream, "line {$this->n}\n");
        $stream = $this->stream;
        fwrite($stream, "again {$this->n}\n");
    }
}
$name = __DIR__ . '/stream-file.tmp';
$stream = fopen($name, 'w+');
for ($i = 0; $i < 3; $i++) {
    $t = new T($stream, $i);
    $t->start();
    $t->join();
    unset($t);
}
/* closing the copies in the threads did not close our stream */
var_dump(fwrite($stream, "main\n"));
rewind($stream);
echo stream_get_contents($stream);
fclose($stream);
?>
--CLEAN--
<?php
@unlink(__DIR__ . '/stream-file.tmp');
?>
--EXPECT--
int(5)
line 0
again 0
line 1
again 1
line 2
again 2
main
