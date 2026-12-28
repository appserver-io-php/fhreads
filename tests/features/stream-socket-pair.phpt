--TEST--
A socket pair between two threads
--FILE--
<?php
class T extends Thread {
    public $socket;
    public function __construct($socket) { $this->socket = $socket; }
    public function run() {
        $socket = $this->socket;
        while (($line = fgets($socket)) !== false && $line !== "quit\n") {
            fwrite($socket, strrev(trim($line)) . "\n");
        }
        fwrite($socket, "bye\n");
    }
}
[$a, $b] = stream_socket_pair(STREAM_PF_UNIX, STREAM_SOCK_STREAM, 0);
$t = new T($b);
fclose($b);
$t->start();
foreach (['abc', 'hello', str_repeat('ab', 5000)] as $message) {
    fwrite($a, "$message\n");
    var_dump(trim(fgets($a)) === strrev($message));
}
fwrite($a, "quit\n");
echo fgets($a);
$t->join();
unset($t);
/* every copy of the other end is closed now */
var_dump(fgets($a), feof($a));
?>
--EXPECT--
bool(true)
bool(true)
bool(true)
bye
bool(false)
bool(true)
