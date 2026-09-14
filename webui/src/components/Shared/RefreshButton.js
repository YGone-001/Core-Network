import PropTypes from 'prop-types';

import styled from 'styled-components';
import oc from 'open-color';

import RefreshIcon from 'react-icons/lib/md/refresh';

const Wrapper = styled.div`
  position: fixed;
  bottom: 2rem;
  right: 7rem;
  width: 3.5rem;
  height: 3.5rem;

  border: 1px solid ${oc.blue[9]};
  color: white;
  background: ${oc.blue[8]};

  border-radius: 2rem;
  font-size: 1.8rem;
  cursor: pointer;

  display: flex;
  align-items: center;
  justify-content: center;

  transition: all .15s;

  &:hover {
    transform: translateY(-0.5rem);
    background: ${oc.blue[6]};
  }
`;

const RefreshButton = ({onClick}) => (
  <Wrapper onClick={onClick}>
    <RefreshIcon/>
  </Wrapper>
);

RefreshButton.propTypes = {
  onClick: PropTypes.func
}

export default RefreshButton;
