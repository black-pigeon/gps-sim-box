"""Exercise ILA data comparison, including tag and lane errors."""
import pathlib
import subprocess
import sys
import tempfile

checker = pathlib.Path(sys.argv[1])
with tempfile.TemporaryDirectory() as tmp:
    root = pathlib.Path(tmp)
    trace, ref = root/'ila.csv', root/'ref.sc16le'
    # Use an origin beyond 32 bits and asymmetric I/Q bytes.
    ref.write_bytes(bytes.fromhex('11112222 fdffbc7a a5ff0080'))
    header = 'Sample in Buffer,valid,sample,i,q\nRadix - HEX,HEX,HEX,HEX,HEX\n'
    invalid = '0,0,00000000,0000,0000\n'
    first = '1,1,100000001,fffd,7abc\n'
    last = 'e,1,100000002,ffa5,8000\n'
    command = [sys.executable, str(checker), str(trace), str(ref),
               '--origin', '0x100000000', '--min-samples', '2']
    for rows, expected in [(invalid+first+last, ''),
                           (first+last.replace('000002','000003'), 'sample tag'),
                           (first+last.replace('ffa5,8000','8000,ffa5'), 'I/Q mismatch'),
                           (first+last.replace('1,1000','x,1000'), 'invalid valid'),
                           (first, 'fewer than'), (invalid, 'fewer than')]:
        trace.write_text(header+rows, encoding='utf-8')
        result = subprocess.run(command, capture_output=True, text=True, check=False)
        assert (result.returncode == 0 and 'PASS' in result.stdout if not expected else
                result.returncode != 0 and expected in result.stderr), (result.stdout, result.stderr)
    ref.write_bytes(bytes(12))
    trace.write_text(header+first.replace('fffd,7abc','0000,0000')+last.replace('ffa5,8000','0000,0000'), encoding='utf-8')
    result = subprocess.run(command, capture_output=True, text=True, check=False)
    assert result.returncode != 0 and 'all zero' in result.stderr, (result.stdout, result.stderr)
