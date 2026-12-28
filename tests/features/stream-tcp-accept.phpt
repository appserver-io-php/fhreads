--TEST--
Several threads accept connections of one listening socket
--FILE--
<?php
class Acceptor extends Thread {
    public $server;
    public $accepted = 0;
    public function __construct($server) { $this->server = $server; }
    public function run() {
        $server = $this->server;
        while ($client = @stream_socket_accept($server, 30)) {
            $line = trim(fgets($client));
            if ($line === 'quit') {
                fclose($client);
                return;
            }
            $this->accepted++;
            fwrite($client, "echo $line\n");
            fclose($client);
        }
        echo "accept failed\n";
    }
}
$server = stream_socket_server('tcp://127.0.0.1:0', $errno, $error);
$address = 'tcp://' . stream_socket_get_name($server, false);
$threads = [];
for ($i = 0; $i < 4; $i++) {
    $threads[$i] = new Acceptor($server);
    $threads[$i]->start();
}
$wrong = 0;
for ($i = 0; $i < 100; $i++) {
    $client = stream_socket_client($address, $errno, $error, 30);
    fwrite($client, "$i\n");
    if (stream_get_contents($client) !== "echo $i\n") {
        $wrong++;
    }
    fclose($client);
}
$clients = [];
foreach ($threads as $i => $thread) {
    $clients[$i] = stream_socket_client($address, $errno, $error, 30);
    fwrite($clients[$i], "quit\n");
}
$accepted = 0;
foreach ($threads as $thread) {
    $thread->join();
    $accepted += $thread->accepted;
}
var_dump($wrong, $accepted);
?>
--EXPECT--
int(0)
int(100)
