--TEST--
A stream opened by a finished thread, and one closed by its creator
--FILE--
<?php
class T extends Thread {
    public $stream;
    public function run() {
        $stream = tmpfile();
        fwrite($stream, 'from the thread');
        $this->stream = $stream;
    }
}
$t = new T;
$t->start();
$t->join();
$stream = $t->stream;
rewind($stream);
var_dump(stream_get_contents($stream));

$holder = new Threaded;
$file = tmpfile();
fwrite($file, 'still there');
$holder->file = $file;
fclose($file);
$copy = $holder->file;
rewind($copy);
var_dump(stream_get_contents($copy));

$closed = tmpfile();
fclose($closed);
try {
    $holder->closed = $closed;
    var_dump(is_resource($holder->closed));
} catch (RuntimeException $e) {
    var_dump(false);
}
?>
--EXPECT--
string(15) "from the thread"
string(11) "still there"
bool(false)
