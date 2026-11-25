function chips = gps_ca(prn)
%GPS_CA One L1 C/A period as uint8 binary chips (0 maps to +1).
% IS-GPS-200N Table 3-Ia, PRNs 1:32. No toolbox required.
if ~isscalar(prn) || ~isfinite(prn) || prn~=fix(prn) || prn<1 || prn>32
    error('gnss:InvalidPrn','GPS C/A PRN must be an integer from 1 to 32');
end
taps = [2 6;3 7;4 8;5 9;1 9;2 10;1 8;2 9;3 10;2 3;3 4;5 6; ...
    6 7;7 8;8 9;9 10;1 4;2 5;3 6;4 7;5 8;6 9;1 3;4 6; ...
    5 7;6 8;7 9;8 10;1 6;2 7;3 8;4 9];
g1=true(1,10); g2=true(1,10);
chips=zeros(1,1023,'uint8');
for k=1:1023
    chips(k)=xor(g1(10),xor(g2(taps(prn,1)),g2(taps(prn,2))));
    f1=xor(g1(3),g1(10));
    f2=mod(sum(g2([2 3 6 8 9 10])),2)~=0;
    g1=[f1 g1(1:9)]; g2=[f2 g2(1:9)];
end
end
