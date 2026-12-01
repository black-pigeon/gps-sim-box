function code=bds_bch15(bits)
%BDS_BCH15 Systematic BCH(15,11,1), MSB first; B1I ICD §5.1.3.
bits=bds_validate_bits(bits,11);
remainder=uint16(sum(double(bits).*2.^(14:-1:4)));
% Divide X^4 times the information polynomial by X^4 + X + 1.
for shift=10:-1:0
    if bitget(remainder,5+shift)
        remainder=bitxor(remainder,bitshift(uint16(19),shift));
    end
end
code=[bits uint8(bitget(remainder,4:-1:1))];
end
