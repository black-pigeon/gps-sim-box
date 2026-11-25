function test_gps()
% A swapped shift direction, PRN tap, time carry or orbit sign must fail.
% First ten chips: IS-GPS-200N Table 3-Ia octal values, MSB first.
prns = [1 2 3 4 5 6 7 8];
octal = {'1440','1620','1710','1744','1133','1455','1131','1454'};
for n = 1:numel(prns)
    code = gnss.gps_ca(prns(n));
    expected = bitget(uint16(base2dec(octal{n},8)),10:-1:1);
    assert(isequal(code(1:10),uint8(expected)), 'C/A ICD prefix mismatch');
    assert(numel(code)==1023 && all(code==0 | code==1));
    bipolar = 1-2*double(code);
    r = real(ifft(abs(fft(bipolar)).^2));
    assert(abs(r(1)-1023)<1e-8);
    assert(max(abs(r(2:end)))<=65+1e-8, 'C/A correlation sidelobe');
end
must_fail(@() gnss.gps_ca(0));
must_fail(@() gnss.gps_ca(33));
must_fail(@() gnss.gps_ca(1.5));
t = gnss.gps_time(0,-0.25);
assert(t.week==-1 && abs(t.tow-604799.75)<1e-10);
t = gnss.gps_time(2200,604800.125);
assert(t.week==2201 && t.tow==0.125);
must_fail(@() gnss.gps_time(1,NaN));
must_fail(@() gnss.gps_time(1.5,0));
fprintf('GPS code and time tests passed\n');
end

function must_fail(f)
failed = false;
try
    f();
catch exception
    failed = startsWith(exception.identifier,'gnss:');
end
assert(failed, 'Invalid input was accepted or raised an unrelated error');
end
