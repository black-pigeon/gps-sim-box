function test_bds_d1()
% Independent positional syndrome map from B1I ICD Table 5-2 (MSB first).
columns=uint8([9 13 15 14 7 10 5 11 12 6 3 8 4 2 1]);
for message=0:2047
    data=uint8(bitget(uint16(message),11:-1:1));
    code=gnss.bds_bch15(data);
    assert(isequal(code(1:11),data) && syndrome(code,columns)==0);
end
first=uint8('11100010010000000000000001'-'0');
a=uint8('00000000001'-'0'); b=uint8('10000000000'-'0');
wire=gnss.bds_d1_subframe([first repmat([a b],1,9)]);
assert(isequal(size(wire),[1 300]));
assert(isequal(wire(1:30),uint8('111000100100000000000000010011'-'0')));
pair=uint8('010000000000000000001001001011'-'0');
assert(isequal(wire(31:end),repmat(pair,1,9)));
assert(syndrome(wire(31:2:60),columns)==0 && syndrome(wire(32:2:60),columns)==0);
code=uint8('00000100110101001110'-'0');
assert(isequal(gnss.bds_d1_nh([0 1 0]),[code 1-code code]));
for f={@() gnss.bds_bch15(ones(1,10)), @() gnss.bds_d1_subframe(ones(1,225)), ...
        @() gnss.bds_d1_nh([1 NaN]), @() gnss.bds_d1_nh([0 2]), @() gnss.bds_d1_nh(eye(2))}
    try
        f{1}(); error('Expected invalid bits');
    catch exc
        assert(strcmp(exc.identifier,'gnss:InvalidBits'));
    end
end
fprintf('BDS D1: 2048 BCH words, subframe ordering and NH bit boundary verified\n');
end

function s=syndrome(code,columns)
s=uint8(0);
for k=find(code)
    s=bitxor(s,columns(k));
end
end
