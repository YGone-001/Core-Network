import PropTypes from 'prop-types';

import styled from 'styled-components';
import oc from 'open-color';
import { media } from 'helpers/style-utils';

import SearchIcon from 'react-icons/lib/md/search';
import ClearIcon from 'react-icons/lib/md/clear';

const Wrapper = styled.div`
  display: flex;
  align-items: center;

  width: 700px;
  margin: 2rem auto 1rem auto;

  background: white;
  color: ${oc.gray[6]};
  box-shadow: 0 1px 3px rgba(0,0,0,0.12), 0 1px 2px rgba(0,0,0,0.24);
  transition: all 0.3s cubic-bezier(.25,.8,.25,1);

  &:hover {
    box-shadow: 0 10px 20px rgba(0,0,0,0.19), 0 6px 6px rgba(0,0,0,0.23);
  }

  ${media.tablet`
    width: 400px;
  `}

  ${media.mobile`
    margin: 0rem auto;
    width: 100%;
  `}
`;

const SearchIconWrapper = styled.div`
  display: inline-flex;
  margin-left: 1rem;
  font-size: 1.5rem;
`

const Input = styled.input`
  padding : 1rem;
  margin: 0 auto;
  width: 100%;

  font-size: 1.5rem;

  cursor: text;

  border: none;
  outline: none;
`
const ClearIconWrapper = styled.div`
  display: inline-flex;
  margin-right: 1rem;
  font-size: 1.5rem;

  cursor: pointer;
`

const StatusSelect = styled.select`
  padding: 0.8rem;
  margin-right: 0.5rem;
  font-size: 1rem;
  border: 1px solid ${oc.gray[3]};
  border-radius: 4px;
  background: white;
  color: ${oc.gray[7]};
  cursor: pointer;
  outline: none;

  &:focus {
    border-color: ${oc.indigo[5]};
  }
`

const SearchBar = ({ value, status, placeholder, onChange, onStatusChange, onClear }) => (
  <Wrapper>
    <SearchIconWrapper><SearchIcon/></SearchIconWrapper>
    <Input
      placeholder={placeholder || 'Search...'}
      value={value}
      onChange={onChange}/>
    {onStatusChange &&
      <StatusSelect value={status} onChange={onStatusChange}>
        <option value="all">All Status</option>
        <option value="active">Active</option>
        <option value="suspended">Suspended</option>
      </StatusSelect>
    }
    {value !== '' &&
      <ClearIconWrapper onClick={onClear}>
        <ClearIcon/>
      </ClearIconWrapper>
    }
  </Wrapper>
)

SearchBar.propTypes = {
  value: PropTypes.string,
  status: PropTypes.string,
  placeholder: PropTypes.string,
  onChange: PropTypes.func,
  onStatusChange: PropTypes.func,
  onClear: PropTypes.func
};

export default SearchBar;
