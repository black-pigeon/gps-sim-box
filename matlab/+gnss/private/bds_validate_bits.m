function bits=bds_validate_bits(bits,count)
% Normalize a nonempty vector of binary navigation bits to a uint8 row.
if ~(islogical(bits) || isnumeric(bits)) || ~isreal(bits) || ~isvector(bits) || ...
        isempty(bits) || (count~=0 && numel(bits)~=count) || any(bits(:)~=0 & bits(:)~=1)
    error('gnss:InvalidBits','Expected a binary vector with the specified length');
end
bits=reshape(uint8(bits),1,[]);
end
